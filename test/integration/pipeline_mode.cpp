// Copyright (c) 2024-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   using tao::pq::internal::expect;

   void check_ownership( tao::pq::connection& c )
   {
      const auto log = std::make_shared< tao::pq::log >();
      const auto fail = []( const auto&... ) { TEST_FAILED; };
      log->connection.enter_pipeline_mode.before = fail;
      log->connection.exit_pipeline_mode.before = fail;
      log->connection.get_result.before = fail;
      log->connection.wait = fail;
      log->connection.timeout = fail;

      const auto tr = c.direct();
      expect( [ & ] { return c.pipeline(); } );
      tr->send( "SELECT 42" );
      c.set_log_handler( log );
      c.set_deadline( std::chrono::steady_clock::now() );
      expect( [ & ] { return tr->pipeline(); } );
      c.reset_deadline();
      c.reset_log_handler();
      TEST_ASSERT( tr->get_result().as< int >() == 42 );
      tr->commit();

      const auto parent = c.transaction();
      const auto pl = parent->pipeline();
      c.set_log_handler( log );
      expect( [ & ] { return parent->pipeline(); } );
      expect( [ & ] { return c.pipeline(); } );
      expect( [ & ] { return pl->get_result(); } );
      expect( [ & ] { return pl->try_get_result(); } );
      expect( [ & ] { pl->consume_sync(); } );
      c.reset_log_handler();
      pl->send( "SELECT 44" );
      pl->send_flush_request();
      expect( [ & ] { pl->finish(); } );
      pl->sync();
      c.set_log_handler( log );
      c.set_deadline( std::chrono::steady_clock::now() );
      expect( [ & ] { pl->consume_sync(); } );
      expect( [ & ] { pl->finish(); } );
      c.reset_deadline();
      c.reset_log_handler();
      TEST_ASSERT( pl->get_result().as< int >() == 44 );
      expect( [ & ] { pl->set_chunk_mode( { .rows_per_chunk = 1 } ); } );
      expect( [ & ] { pl->finish(); } );
      pl->consume_sync();
      pl->finish();
      parent->commit();
      TEST_ASSERT( c.is_idle() );
   }

   void check_conversion_after_exit( const std::shared_ptr< tao::pq::connection >& connection )
   {
      const auto pipeline = connection->pipeline();
      pipeline->send( "SELECT $1", 42 );
      pipeline->send( "SELECT $1", 43 );
      pipeline->sync();

      const auto first_result = pipeline->get_result();
      const auto second_result = pipeline->get_result();
      pipeline->consume_sync();
      pipeline->finish();

      const auto first = first_result.as< int >();
      const auto second = second_result.as< int >();
      TEST_ASSERT( ( first == 42 ) && ( second == 43 ) );
      expect< tao::pq::conversion_error >( [ & ] { return first_result.as< char >(); } );
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT 1" ).as< int >() == 1 );
   }

   void check_conversion_with_pending_results( tao::pq::connection& c )
   {
      const auto pl = c.pipeline();
      pl->send( "SELECT 'invalid'" );
      pl->send( "SELECT 42" );
      pl->sync();
      pl->send( "SELECT 43" );
      pl->sync();

      const auto first = pl->get_result();
      expect< tao::pq::conversion_error >( [ & ] { return first.as< int >(); } );
      TEST_ASSERT( first.as< std::string >() == "invalid" );
      TEST_ASSERT( pl->get_result().as< int >() == 42 );
      pl->consume_sync();
      TEST_ASSERT( pl->get_result().as< int >() == 43 );
      pl->consume_sync();
      pl->finish();
      TEST_ASSERT( c.execute( "SELECT 1" ).as< int >() == 1 );
   }

   void check_failed_transaction( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE pipeline_tx (id integer)" );
      const auto tr = c.transaction();
      const auto pl = tr->pipeline();
      pl->send( "INSERT INTO pipeline_tx VALUES (1)" );
      pl->sync();
      pl->send( "INSERT INTO pipeline_tx VALUES (2)" );
      pl->send( "SELECT 1 / 0" );
      pl->send( "INSERT INTO pipeline_tx VALUES (3)" );
      pl->sync();
      pl->send( "INSERT INTO pipeline_tx VALUES (4)" );
      pl->sync();

      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      pl->consume_sync();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      expect< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
      pl->consume_sync();

      // Sync ends the skip period, but the transaction still needs rollback.
      expect< tao::pq::in_failed_sql_transaction >( [ & ] { return pl->get_result(); } );
      pl->consume_sync();
      pl->finish();
      TEST_ASSERT( c.is_open() && ( c.pipeline_status() == tao::pq::pipeline_status::off ) );
      TEST_ASSERT( c.transaction_status() == tao::pq::transaction_status::error );
      tr->rollback();
      TEST_ASSERT( c.execute( "SELECT id FROM pipeline_tx" ).empty() );
   }

   void check_savepoint_recovery( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE pipeline_savepoint (id integer)" );
      const auto parent = c.transaction();
      parent->execute( "INSERT INTO pipeline_savepoint VALUES (1)" );
      const auto child = parent->subtransaction();
      const auto pl = child->pipeline();
      pl->send( "INSERT INTO pipeline_savepoint VALUES (2)" );
      pl->send( "SELECT 1 / 0" );
      pl->send( "INSERT INTO pipeline_savepoint VALUES (3)" );
      pl->sync();

      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      expect< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
      pl->consume_sync();
      pl->finish();
      child->rollback();

      parent->execute( "INSERT INTO pipeline_savepoint VALUES (4)" );
      parent->commit();
      TEST_ASSERT( c.execute( "SELECT id FROM pipeline_savepoint ORDER BY id" ).as_container< std::vector< int > >() == std::vector< int >{ 1, 4 } );
   }

   void check_partial_submission( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE pipeline_partial (id integer)" );
      using namespace std::string_literals;
      const auto invalid = "SELECT 0\0ignored"s;
      {
         const auto pl = c.pipeline();
         pl->send( "INSERT INTO pipeline_partial VALUES (1)" );
         expect< std::invalid_argument >( [ & ] { pl->send( invalid ); } );
         pl->send( "INSERT INTO pipeline_partial VALUES (2)" );
         pl->sync();

         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         pl->consume_sync();
         pl->finish();
      }

      const auto committed_ids = [ & ] {
         return c.execute( "SELECT id FROM pipeline_partial ORDER BY id" ).as_container< std::vector< int > >();
      };
      const auto before = committed_ids();
      TEST_ASSERT( before == std::vector< int >{ 1, 2 } );

      const auto tr = c.transaction();
      const auto pl = tr->pipeline();
      pl->send( "INSERT INTO pipeline_partial VALUES (3)" );
      expect< std::invalid_argument >( [ & ] { pl->send( invalid ); } );
      pl->sync();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      pl->consume_sync();
      pl->finish();
      tr->rollback();
      TEST_ASSERT( committed_ids() == before );
   }

   void check_streaming_error( tao::pq::connection& c )
   {
      for( const int chunk_size : { 1, 2 } ) {
         const auto pl = c.pipeline();
         pl->send( "SELECT 10 / i FROM generate_series(2, 0, -1) i" );
         pl->send( "SELECT 42" );
         pl->sync();
         pl->send( "SELECT 43" );
         pl->sync();

         const auto set_mode = [ & ] {
            pl->set_chunk_mode( { .rows_per_chunk = chunk_size } );
         };
         set_mode();
         std::vector< int > values;
         for( int i = 0; i < 2; i += chunk_size ) {
            const auto chunk = pl->get_result();
            TEST_ASSERT( chunk.status() == tao::pq::result_status::tuples_chunk );
            TEST_ASSERT( chunk.size() == static_cast< std::size_t >( chunk_size ) );
            for( const auto value : chunk.iter< int >() ) {
               values.push_back( value );
            }
         }
         TEST_ASSERT( values == std::vector< int >{ 5, 10 } );

         // libpq already has the skipped response. Mode selection must leave it pending.
         expect< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
         expect< tao::pq::error >( set_mode );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
         pl->consume_sync();
         set_mode();
         const auto rows = pl->get_result();
         TEST_ASSERT( rows.status() == tao::pq::result_status::tuples_chunk );
         TEST_ASSERT( rows.as< int >() == 43 );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::tuples_ok );
         pl->consume_sync();
         pl->finish();
         TEST_ASSERT( c.execute( "SELECT 1" ).as< int >() == 1 );
      }
   }

   void check_groups( tao::pq::connection& c )
   {
      const auto id = c.prepare( "pipeline_series", "SELECT generate_series(1, 3)" );
      for( const int chunk_size : { 1, 2 } ) {
         const auto pl = c.pipeline();
         pl->send( id );
         expect( [ & ] { pl->consume_sync(); } );
         pl->sync();
         pl->sync();
         pl->send( "SELECT 1 / 0" );
         pl->send( "SELECT 0" );
         pl->sync();
         pl->send( "SELECT 42" );
         expect< std::invalid_argument >( [ & ] { pl->set_chunk_mode( {} ); } );
         pl->set_chunk_mode( { .rows_per_chunk = chunk_size } );
         expect( [ & ] { pl->consume_sync(); } );
         TEST_ASSERT( pl->get_result().size() == static_cast< std::size_t >( chunk_size ) );
         if( chunk_size == 1 ) {
            TEST_ASSERT( pl->get_result().as< int >() == 2 );
         }
         TEST_ASSERT( pl->get_result().as< int >() == 3 );
         expect( [ & ] { pl->consume_sync(); } );
         TEST_ASSERT( pl->get_result().empty() );
         pl->consume_sync();
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_sync );
         expect( [ & ] { pl->consume_sync(); } );
         expect< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
         expect( [ & ] { pl->consume_sync(); } );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
         pl->consume_sync();
         expect( [ & ] { pl->consume_sync(); } );
         pl->sync();
         TEST_ASSERT( pl->get_result().as< int >() == 42 );
         pl->consume_sync();
         expect( [ & ] { pl->consume_sync(); } );
         pl->finish();
      }
      c.deallocate( id );
   }

   void check_open_group( tao::pq::connection& c )
   {
      const auto pl = c.pipeline();
      static_assert( noexcept( pl->has_pending_result() ) );
      static_assert( noexcept( pl->needs_sync() ) );
      TEST_ASSERT( !pl->has_pending_result() && !pl->needs_sync() );
      pl->send( "SELECT 1" );
      TEST_ASSERT( pl->has_pending_result() && pl->needs_sync() );
      pl->sync();
      TEST_ASSERT( pl->has_pending_result() && !pl->needs_sync() );
      pl->sync();
      pl->send( "SELECT 2" );
      pl->send( "SELECT 3" );
      pl->send_flush_request();

      TEST_ASSERT( pl->get_result().as< int >() == 1 );
      TEST_ASSERT( pl->has_pending_result() && pl->needs_sync() );
      // The unsynchronized commands behind the markers cannot be streamed yet.
      expect( [ & ] { pl->set_chunk_mode( { .rows_per_chunk = 1 } ); } );
      pl->consume_sync();
      expect( [ & ] { pl->set_chunk_mode( { .rows_per_chunk = 1 } ); } );
      pl->consume_sync();
      TEST_ASSERT( pl->get_result().as< int >() == 2 );
      expect( [ & ] { pl->consume_sync(); } );
      TEST_ASSERT( pl->get_result().as< int >() == 3 );
      TEST_ASSERT( !pl->has_pending_result() && pl->needs_sync() );
      expect( [ & ] { return pl->try_get_result(); } );
      expect( [ & ] { pl->finish(); } );

      // Sync still needs a marker even though both responses were consumed.
      pl->sync();
      TEST_ASSERT( pl->has_pending_result() && !pl->needs_sync() );
      expect( [ & ] { pl->finish(); } );
      pl->consume_sync();
      TEST_ASSERT( !pl->has_pending_result() && !pl->needs_sync() );
      pl->finish();
      TEST_ASSERT( !pl->has_pending_result() && !pl->needs_sync() );
      TEST_ASSERT( c.is_idle() );
   }

   void check_flush_request( tao::pq::connection& conn )
   {
      using namespace std::chrono_literals;
      conn.set_timeout( 5s );

      conn.execute( "CREATE TEMP TABLE pipeline_flush (id integer)" );
      const auto pl = conn.pipeline();
      pl->send( "INSERT INTO pipeline_flush VALUES (1) RETURNING id" );
      pl->send( "SELECT 2" );
      pl->send_flush_request();
      TEST_ASSERT( pl->get_result().as< int >() == 1 );
      TEST_ASSERT( pl->get_result().as< int >() == 2 );
      expect( [ & ] { pl->consume_sync(); } );
      expect( [ & ] { pl->finish(); } );
      TEST_ASSERT( conn.pipeline_status() == tao::pq::pipeline_status::on );

      // A flush produces no result and leaves this implicit transaction open.
      pl->send( "SELECT 1 / 0" );
      pl->send_flush_request();
      expect< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
      TEST_ASSERT( conn.pipeline_status() == tao::pq::pipeline_status::aborted );
      pl->send( "SELECT 3" );
      pl->sync();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
      pl->consume_sync();

      pl->send( "INSERT INTO pipeline_flush VALUES (4) RETURNING id" );
      pl->send_flush_request();
      TEST_ASSERT( pl->get_result().as< int >() == 4 );
      pl->send( "INSERT INTO pipeline_flush VALUES (5)" );
      pl->sync();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      pl->consume_sync();
      pl->finish();
      TEST_ASSERT( conn.execute( "SELECT id FROM pipeline_flush ORDER BY id" ).as_container< std::vector< int > >() == std::vector< int >{ 4, 5 } );
      expect( [ & ] { pl->send_flush_request(); } );
      TEST_ASSERT( conn.is_idle() );
      conn.reset_timeout();
   }

   void check_streaming_mode( tao::pq::connection& conn, const tao::pq::stream_options options )
   {
      {
         const auto tr = conn.direct();
         expect( [ & ] { tr->set_chunk_mode( options ); } );
         tr->pipeline()->finish();
         tr->send( "SELECT 1" );
         tr->set_chunk_mode( options );
         TEST_ASSERT( tr->get_result().as< int >() == 1 );
         TEST_ASSERT( tr->get_result().empty() );
      }
      expect( [ & ] { return conn.pipeline(); } );
      TEST_ASSERT( conn.is_idle() && ( conn.pipeline_status() == tao::pq::pipeline_status::off ) );
      TEST_ASSERT( conn.execute( "SELECT 42" ).as< int >() == 42 );
      const auto pl = conn.pipeline();
      pl->send( "SELECT generate_series(1, 3)" );
      pl->sync();
      TEST_ASSERT( pl->get_result().size() == 3 );
      pl->consume_sync();
      pl->finish();
   }

   void check_pooled_streaming_mode( const std::string& connection_string, const tao::pq::stream_options options )
   {
      const auto pool = tao::pq::connection_pool::create( connection_string );
      {
         const auto tr = pool->connection()->direct();
         tr->send( "SELECT 1" );
         tr->set_chunk_mode( options );
         TEST_ASSERT( tr->get_result().size() == 1 );
         TEST_ASSERT( tr->get_result().empty() );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
      {
         const auto pl = pool->connection()->pipeline();
         pl->send( "SELECT generate_series(1, 3)" );
         pl->sync();
         TEST_ASSERT( pl->get_result().size() == 3 );
         pl->consume_sync();
         pl->finish();
      }
      {
         const auto tr = pool->connection()->direct();
         tr->send( "SELECT 1" );
         tr->set_chunk_mode( options );
         TEST_ASSERT( tr->get_result().size() == 1 );
         TEST_ASSERT( tr->get_result().empty() );
         TEST_ASSERT( tr->execute( "SELECT generate_series(1, 3)" ).size() == 3 );
      }
      TEST_ASSERT( pool->statistics().idle == 1 );
   }

   void check_prepared_operations( tao::pq::connection& c )
   {
      const auto reject_management = [ & ] {
         expect( [ & ] { return c.prepare( "pipeline_prepare", "SELECT 42" ); } );
         expect( [ & ] { return c.describe( "pipeline_prepare" ); } );
         expect( [ & ] { c.deallocate( "pipeline_prepare" ); } );
      };
      const auto pl = c.pipeline();
      pl->send( "SET application_name TO DEFAULT" );
      pl->sync();
      reject_management();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      pl->consume_sync();
      TEST_ASSERT( c.is_idle() );
      reject_management();
      pl->finish();

      const auto pipeline_prepare = c.prepare( "pipeline_prepare", "SELECT 42" );
      TEST_ASSERT( c.execute( pipeline_prepare ).as< int >() == 42 );
      c.deallocate( pipeline_prepare );
   }

   void check_command_tags( tao::pq::connection& c )
   {
      const auto pl = c.pipeline();
      pl->send( "SELECT 1" );
      pl->sync();
      pl->send( "SELECT 2" );
      pl->sync();
      const auto first = pl->get_result();
      TEST_ASSERT( ( first.as< int >() == 1 ) && ( first.command_tag() == "SELECT 1" ) );
      const auto sync = pl->get_result();
      TEST_ASSERT( sync.status() == tao::pq::result_status::pipeline_sync );
      TEST_ASSERT( sync.command_tag().empty() );
      TEST_ASSERT( pl->get_result().as< int >() == 2 );
      pl->consume_sync();
      pl->finish();
   }

   void check_pipeline_lifetime( tao::pq::connection& c )
   {
      const auto tr = c.transaction();
      const auto pl = tr->pipeline();
      pl->send( "SELECT 42" );
      pl->sync();
      expect( [ & ] { pl->finish(); } );
      expect( [ & ] { return tr->execute( "SELECT 1" ); } );
      TEST_ASSERT( pl->get_result().as< int >() == 42 );
      pl->consume_sync();
      expect( [ & ] { return tr->pipeline(); } );
      expect( [ & ] { return tr->subtransaction(); } );
      pl->finish();
      pl->finish();
      TEST_ASSERT( tr->execute( "SELECT 1" ).as< int >() == 1 );
      tr->commit();
      const auto next = c.pipeline();
      next->sync();
      expect( [ & ] { pl->sync(); } );
      expect( [ & ] { pl->consume_sync(); } );
      next->consume_sync();
      TEST_ASSERT( c.is_idle() );
      expect( [ & ] { return c.pipeline(); } );
      expect( [ & ] { return c.transaction(); } );
      expect( [ & ] { return c.direct(); } );
      next->finish();
      next->finish();
      TEST_ASSERT( !next->connection() );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_pool_reuse( const std::string& connection_string )
   {
      const auto pool = tao::pq::connection_pool::create( connection_string );
      {
         const auto pl = pool->connection()->pipeline();
         TEST_ASSERT( pool->statistics().borrowed == 1 );
         pl->finish();
         const auto stats = pool->statistics();
         TEST_ASSERT( ( stats.borrowed == 0 ) && ( stats.idle == 1 ) );
      }
      {
         const auto c = pool->connection();
         const auto pl = c->pipeline();
         pl->send( "SELECT 42" );
         pl->sync();
         expect( [ & ] { pl->consume_sync(); } );
         TEST_ASSERT( pl->get_result().as< int >() == 42 );
         pl->consume_sync();
      }
      TEST_ASSERT( pool->statistics().idle == 1 );
      {
         const auto c = pool->connection();
         {
            const auto pl = c->pipeline();
            pl->send( "SELECT 42" );
            expect( [ & ] { pl->consume_sync(); } );
         }
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
      TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
      {
         const auto c = pool->connection();
         const auto id = c->prepare( "flushed", "SELECT 42" );
         {
            const auto pl = c->pipeline();
            pl->send( id );
            pl->send_flush_request();
            TEST_ASSERT( pl->get_result().as< int >() == 42 );
         }
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
   }

   void check_closed_connection( const std::string& connection_string )
   {
      const auto closed = tao::pq::connection::create( connection_string );
      closed->close();
      expect< tao::pq::connection_error >( [ & ] { return closed->pipeline(); } );

      const auto c = tao::pq::connection::create( connection_string );
      const auto pl = c->pipeline();
      pl->send( "SELECT 1" );
      c->close();
      TEST_ASSERT( !pl->has_pending_result() && !pl->needs_sync() );
      expect< tao::pq::connection_error >( [ & ] { pl->send_flush_request(); } );
      expect< tao::pq::connection_error >( [ & ] { pl->sync(); } );
      expect< tao::pq::connection_error >( [ & ] { pl->consume_sync(); } );
      expect< tao::pq::connection_error >( [ & ] { pl->finish(); } );
   }

   void interleave_groups( tao::pq::pipeline& pl )
   {
      pl.send( "SELECT 42" );
      pl.send( "SELECT 1234" );
      pl.sync();

      TEST_ASSERT( pl.get_result().as< int >() == 42 );

      pl.send( "SELECT 1701" );
      pl.sync();

      TEST_ASSERT( pl.get_result().as< int >() == 1234 );
      pl.consume_sync();

      TEST_ASSERT( pl.get_result().as< int >() == 1701 );
      pl.consume_sync();

      pl.finish();
   }

   void check_interleaving( tao::pq::connection& c )
   {
      {
         const auto pl = c.pipeline();
         TEST_ASSERT( c.pipeline_status() == tao::pq::pipeline_status::on );
         interleave_groups( *pl );
         TEST_ASSERT( c.pipeline_status() == tao::pq::pipeline_status::off );
      }
      {
         const auto tr = c.transaction();
         const auto pl = tr->pipeline();
         interleave_groups( *pl );
         TEST_ASSERT( c.transaction_status() == tao::pq::transaction_status::in_transaction );
         tr->rollback();
      }
   }

   void check_prepared_streaming( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE tao_pipeline_mode ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

      const auto insert_user = c.prepare( "insert_user", "INSERT INTO tao_pipeline_mode ( name, age ) VALUES ( $1, $2 )" );

      const auto pl = c.pipeline();

      pl->send( insert_user, "Morgan", 42 );
      pl->send( insert_user, "Tom", 41 );
      pl->send( insert_user, "Jerry", 29 );
      pl->sync();

      TEST_ASSERT( pl->get_result().rows_affected() == 1 );  // morgan
      TEST_ASSERT( pl->get_result().rows_affected() == 1 );  // tom
      TEST_ASSERT( pl->get_result().rows_affected() == 1 );  // jerry
      TEST_EXECUTE( pl->consume_sync() );

      pl->send( "SELECT name, age FROM tao_pipeline_mode" );
      pl->send( "SELECT name, age FROM tao_pipeline_mode" );
      pl->sync();

      pl->set_chunk_mode( { .rows_per_chunk = 1 } );

      TEST_ASSERT( pl->get_result().size() == 1 );
      TEST_ASSERT( pl->get_result().size() == 1 );
      TEST_ASSERT( pl->get_result().size() == 1 );
      TEST_ASSERT( pl->get_result().empty() );

      TEST_ASSERT( pl->get_result().size() == 3 );

      TEST_EXECUTE( pl->consume_sync() );

      // Choose the result mode separately for each queued query.
      pl->send( "SELECT name, age FROM tao_pipeline_mode ORDER BY age" );
      pl->send( "SELECT name, age FROM tao_pipeline_mode ORDER BY age" );
      pl->sync();
      pl->send( "SELECT name, age FROM tao_pipeline_mode ORDER BY age" );
      pl->sync();
      for( int query = 0; query < 3; ++query ) {
         pl->set_chunk_mode( { .rows_per_chunk = 1 } );
         for( const int age : { 29, 41, 42 } ) {
            const auto row = pl->get_result();
            TEST_ASSERT( row.status() == tao::pq::result_status::tuples_chunk );
            TEST_ASSERT( row.size() == 1 );
            TEST_ASSERT( row[ 0 ][ "age" ].as< int >() == age );
         }
         const auto end = pl->get_result();
         TEST_ASSERT( end.status() == tao::pq::result_status::tuples_ok );
         TEST_ASSERT( end.empty() );
         if( query != 0 ) {
            pl->consume_sync();
         }
      }
      pl->finish();
   }

   void check_notifications( tao::pq::connection& c )
   {
      int notifications = 0;
      c.set_notification_handler( "taopq_pipeline", [ & ]( const auto& ) { ++notifications; } );
      c.listen( "taopq_pipeline" );
      const auto pl = c.pipeline();
      pl->send( "NOTIFY taopq_pipeline" );
      pl->sync();
      pl->send( "SELECT generate_series(1, 3)" );
      pl->sync();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      pl->consume_sync();
      TEST_ASSERT( notifications == 1 );
      pl->set_chunk_mode( { .rows_per_chunk = 2 } );
      TEST_ASSERT( pl->get_result().size() == 2 );
      TEST_ASSERT( pl->get_result().size() == 1 );
      TEST_ASSERT( pl->get_result().empty() );
      pl->consume_sync();
      pl->finish();
      c.unlisten( "taopq_pipeline" );
      c.reset_notification_handler( "taopq_pipeline" );
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();
      const auto connection = tao::pq::connection::create( connection_string );
      TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

      check_ownership( *connection );
      check_conversion_after_exit( connection );
      check_conversion_with_pending_results( *connection );
      check_failed_transaction( *connection );
      check_savepoint_recovery( *connection );
      check_partial_submission( *connection );
      check_streaming_error( *connection );
      check_groups( *connection );
      check_open_group( *connection );
      check_flush_request( *connection );
      for( const int chunk_size : { 1, 2 } ) {
         check_streaming_mode( *connection, { .rows_per_chunk = chunk_size } );
         check_pooled_streaming_mode( connection_string, { .rows_per_chunk = chunk_size } );
      }
      check_prepared_operations( *connection );
      check_command_tags( *connection );
      check_pipeline_lifetime( *connection );
      check_pool_reuse( connection_string );
      check_closed_connection( connection_string );
      check_interleaving( *connection );
      check_prepared_streaming( *connection );
      check_notifications( *connection );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
