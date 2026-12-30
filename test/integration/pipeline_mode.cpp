// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   template< typename T >
   concept has_manual_sync = requires( T& tr ) { tr.consume_pipeline_sync(); };

   static_assert( has_manual_sync< tao::pq::transaction > );
   static_assert( !has_manual_sync< tao::pq::pipeline > );

   template< typename E = std::logic_error >
   void reject( const auto& operation )
   {
      try {
         (void)operation();
      }
      catch( const E& ) {
         return;
      }
      TEST_FAILED;
   }

   void check_ownership( tao::pq::connection& c )
   {
      const auto log = std::make_shared< tao::pq::log >();
      const auto fail = []( const auto&... ) { TEST_FAILED; };
      log->connection.enter_pipeline_mode.before = fail;
      log->connection.exit_pipeline_mode.before = fail;
      log->connection.pipeline_sync.before = fail;
      log->connection.get_result.before = fail;
      log->connection.wait = fail;
      log->connection.timeout = fail;

      const auto tr = c.direct();
      tr->send( "SELECT 42" );
      c.set_log_handler( log );
      c.set_deadline( std::chrono::steady_clock::now() );
      c.exit_pipeline_mode();
      reject( [ & ] { c.pipeline_sync(); } );
      reject( [ & ] { tr->consume_pipeline_sync(); } );
      c.reset_deadline();
      c.reset_log_handler();
      TEST_ASSERT( tr->get_result().as< int >() == 42 );

      c.enter_pipeline_mode();
      reject( [ & ] { return tr->get_result(); } );
      reject( [ & ] { return tr->try_get_result(); } );
      tr->send( "SELECT 43" );
      reject( [ & ] { c.exit_pipeline_mode(); } );
      c.pipeline_sync();
      c.set_log_handler( log );
      c.enter_pipeline_mode();
      reject( [ & ] { return tr->pipeline(); } );
      reject( [ & ] { tr->consume_pipeline_sync(); } );
      c.reset_log_handler();
      reject( [ & ] { c.exit_pipeline_mode(); } );
      TEST_ASSERT( tr->get_result().as< int >() == 43 );
      reject( [ & ] { tr->set_chunk_mode( 1 ); } );
      reject( [ & ] { c.exit_pipeline_mode(); } );
      tr->consume_pipeline_sync();
      c.exit_pipeline_mode();
      tr->commit();

      c.enter_pipeline_mode();
      reject( [ & ] { return c.pipeline(); } );
      TEST_ASSERT( c.pipeline_status() == tao::pq::pipeline_status::on );
      c.exit_pipeline_mode();

      const auto parent = c.transaction();
      const auto pl = parent->pipeline();
      c.set_log_handler( log );
      reject( [ & ] { c.enter_pipeline_mode(); } );
      reject( [ & ] { c.exit_pipeline_mode(); } );
      reject( [ & ] { return parent->pipeline(); } );
      reject( [ & ] { return c.pipeline(); } );
      reject( [ & ] { pl->consume_sync(); } );
      c.reset_log_handler();
      pl->send( "SELECT 44" );
      c.send_flush_request();
      c.pipeline_sync();
      c.set_deadline( std::chrono::steady_clock::now() );
      reject( [ & ] { pl->consume_sync(); } );
      reject( [ & ] { c.exit_pipeline_mode(); } );
      c.reset_deadline();
      TEST_ASSERT( pl->get_result().as< int >() == 44 );
      pl->consume_sync();
      pl->finish();
      parent->commit();
      TEST_ASSERT( c.is_idle() );
   }

   void check_conversion_after_exit( const std::shared_ptr< tao::pq::connection >& connection )
   {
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
         reject< tao::pq::conversion_error >( [ & ] { return first_result.as< char >(); } );
         TEST_ASSERT( connection->is_idle() );
      }
      {
         const auto tr = connection->direct();
         connection->enter_pipeline_mode();
         tr->send( "SELECT $1", 42 );
         tr->send( "SELECT $1", 43 );
         connection->pipeline_sync();

         const auto first_result = tr->get_result();
         const auto second_result = tr->get_result();
         tr->consume_pipeline_sync();
         connection->exit_pipeline_mode();
         tr->commit();

         const auto first = first_result.as< int >();
         const auto second = second_result.as< int >();
         TEST_ASSERT( ( first == 42 ) && ( second == 43 ) );
         reject< tao::pq::conversion_error >( [ & ] { return first_result.as< char >(); } );
         TEST_ASSERT( connection->is_idle() );
      }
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
      reject< tao::pq::conversion_error >( [ & ] { return first.as< int >(); } );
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
      reject< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
      pl->consume_sync();

      // Sync ends the skip period, but the transaction still needs rollback.
      reject< tao::pq::in_failed_sql_transaction >( [ & ] { return pl->get_result(); } );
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
      reject< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
      pl->consume_sync();
      pl->finish();
      child->rollback();

      parent->execute( "INSERT INTO pipeline_savepoint VALUES (4)" );
      parent->commit();
      TEST_ASSERT( c.execute( "SELECT id FROM pipeline_savepoint ORDER BY id" ).vector< int >() == std::vector< int >{ 1, 4 } );
   }

   void check_partial_submission( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE pipeline_partial (id integer)" );
      using namespace std::string_literals;
      const auto invalid = "SELECT 0\0ignored"s;
      {
         const auto pl = c.pipeline();
         pl->send( "INSERT INTO pipeline_partial VALUES (1)" );
         reject< std::invalid_argument >( [ & ] { pl->send( invalid ); } );
         pl->send( "INSERT INTO pipeline_partial VALUES (2)" );
         pl->sync();

         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         pl->consume_sync();
         pl->finish();
      }
      TEST_ASSERT( c.execute( "SELECT id FROM pipeline_partial ORDER BY id" ).vector< int >() == std::vector< int >{ 1, 2 } );

      const auto tr = c.transaction();
      const auto pl = tr->pipeline();
      pl->send( "INSERT INTO pipeline_partial VALUES (3)" );
      reject< std::invalid_argument >( [ & ] { pl->send( invalid ); } );
      pl->sync();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      pl->consume_sync();
      pl->finish();
      tr->rollback();
      TEST_ASSERT( c.execute( "SELECT id FROM pipeline_partial ORDER BY id" ).vector< int >() == std::vector< int >{ 1, 2 } );
   }

   void check_streaming_error( tao::pq::connection& c )
   {
      for( const bool single : { true, false } ) {
         const auto pl = c.pipeline();
         pl->send( "SELECT 10 / i FROM generate_series(2, 0, -1) i" );
         pl->send( "SELECT 42" );
         pl->sync();
         pl->send( "SELECT 43" );
         pl->sync();

         if( single ) {
            pl->set_single_row_mode();
            const auto first = pl->get_result();
            TEST_ASSERT( ( first.status() == tao::pq::result_status::single_tuple ) && ( first.as< int >() == 5 ) );
            const auto second = pl->get_result();
            TEST_ASSERT( ( second.status() == tao::pq::result_status::single_tuple ) && ( second.as< int >() == 10 ) );
         }
         else {
            pl->set_chunk_mode( 2 );
            const auto chunk = pl->get_result();
            TEST_ASSERT( chunk.status() == tao::pq::result_status::tuples_chunk );
            TEST_ASSERT( chunk.vector< int >() == std::vector< int >{ 5, 10 } );
         }
         reject< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
         pl->consume_sync();
         TEST_ASSERT( pl->get_result().as< int >() == 43 );
         pl->consume_sync();
         pl->finish();
         TEST_ASSERT( c.execute( "SELECT 1" ).as< int >() == 1 );
      }
   }

   void check_groups( tao::pq::connection& c )
   {
      const auto id = c.prepare( "pipeline_series", "SELECT generate_series(1, 3)" );
      for( const bool single : { false, true } ) {
         const auto pl = c.pipeline();
         pl->send( id );
         reject( [ & ] { pl->consume_sync(); } );
         pl->sync();
         pl->sync();
         pl->send( "SELECT 1 / 0" );
         pl->send( "SELECT 0" );
         pl->sync();
         pl->send( "SELECT 42" );
         if( single ) {
            pl->set_single_row_mode();
         }
         else {
            pl->set_chunk_mode( 2 );
         }
         reject( [ & ] { pl->consume_sync(); } );
         TEST_ASSERT( pl->get_result().size() == ( single ? 1U : 2U ) );
         if( single ) {
            TEST_ASSERT( pl->get_result().as< int >() == 2 );
         }
         TEST_ASSERT( pl->get_result().as< int >() == 3 );
         reject( [ & ] { pl->consume_sync(); } );
         TEST_ASSERT( pl->get_result().empty() );
         pl->consume_sync();
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_sync );
         reject( [ & ] { pl->consume_sync(); } );
         reject< tao::pq::division_by_zero >( [ & ] { return pl->get_result(); } );
         reject( [ & ] { pl->consume_sync(); } );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_aborted );
         pl->consume_sync();
         reject( [ & ] { pl->consume_sync(); } );
         pl->sync();
         TEST_ASSERT( pl->get_result().as< int >() == 42 );
         pl->consume_sync();
         reject( [ & ] { pl->consume_sync(); } );
         pl->finish();
      }
      c.deallocate( id );
   }

   void check_open_group( tao::pq::connection& c )
   {
      const auto pl = c.pipeline();
      pl->send( "SELECT 1" );
      pl->sync();
      pl->sync();
      pl->send( "SELECT 2" );
      pl->send( "SELECT 3" );
      pl->send_flush_request();

      TEST_ASSERT( pl->get_result().as< int >() == 1 );
      // The unsynchronized commands behind the markers cannot be streamed yet.
      reject( [ & ] { pl->set_single_row_mode(); } );
      pl->consume_sync();
      reject( [ & ] { pl->set_chunk_mode( 1 ); } );
      pl->consume_sync();
      TEST_ASSERT( pl->get_result().as< int >() == 2 );
      reject( [ & ] { pl->consume_sync(); } );
      TEST_ASSERT( pl->get_result().as< int >() == 3 );
      reject( [ & ] { return pl->try_get_result(); } );
      reject( [ & ] { pl->finish(); } );

      // Sync still needs a marker even though both responses were consumed.
      pl->sync();
      reject( [ & ] { pl->finish(); } );
      pl->consume_sync();
      pl->finish();
      TEST_ASSERT( c.is_idle() );
   }

   void check_flush_request( tao::pq::connection& conn )
   {
      using namespace std::chrono_literals;
      conn.set_timeout( 5s );
      try {
         conn.send_flush_request();
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         TEST_ASSERT( conn.is_idle() );
      }

      conn.execute( "CREATE TEMP TABLE pipeline_flush (id integer)" );
      const auto pl = conn.pipeline();
      pl->send( "INSERT INTO pipeline_flush VALUES (1) RETURNING id" );
      pl->send( "SELECT 2" );
      pl->send_flush_request();
      TEST_ASSERT( pl->get_result().as< int >() == 1 );
      TEST_ASSERT( pl->get_result().as< int >() == 2 );
      reject( [ & ] { pl->consume_sync(); } );
      try {
         pl->finish();
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         TEST_ASSERT( conn.pipeline_status() == tao::pq::pipeline_status::on );
      }
      // A flush produces no result and leaves this implicit transaction open.
      pl->send( "SELECT 1 / 0" );
      conn.send_flush_request();
      try {
         (void)pl->get_result();
         TEST_FAILED;
      }
      catch( const tao::pq::division_by_zero& ) {
         TEST_ASSERT( conn.pipeline_status() == tao::pq::pipeline_status::aborted );
      }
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
      TEST_ASSERT( conn.execute( "SELECT id FROM pipeline_flush ORDER BY id" ).vector< int >() == std::vector< int >{ 4, 5 } );
      try {
         pl->send_flush_request();
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         TEST_ASSERT( conn.is_idle() );
      }
      conn.reset_timeout();
   }

   void check_streaming_mode( tao::pq::connection& conn, const auto& set_mode )
   {
      {
         const auto tr = conn.direct();
         TEST_THROWS( set_mode( *tr ) );
         tr->pipeline()->finish();
         tr->send( "SELECT 1" );
         set_mode( *tr );
         TEST_ASSERT( tr->get_result().as< int >() == 1 );
         TEST_ASSERT( tr->get_result().empty() );
      }
      try {
         (void)conn.pipeline();
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         TEST_ASSERT( conn.is_idle() && ( conn.pipeline_status() == tao::pq::pipeline_status::off ) );
      }
      TEST_ASSERT( conn.execute( "SELECT 42" ).as< int >() == 42 );
      const auto pl = conn.pipeline();
      pl->send( "SELECT generate_series(1, 3)" );
      pl->sync();
      TEST_ASSERT( pl->get_result().size() == 3 );
      pl->consume_sync();
      pl->finish();
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();

      // open a connection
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
      check_streaming_mode( *connection, []( auto& tr ) { tr.set_single_row_mode(); } );
      check_streaming_mode( *connection, []( auto& tr ) { tr.set_chunk_mode( 2 ); } );

      const auto check_pooled_mode = [ & ]( const auto& set_mode ) {
         const auto pool = tao::pq::connection_pool::create( connection_string );
         {
            const auto tr = pool->connection()->direct();
            tr->send( "SELECT 1" );
            set_mode( *tr );
            TEST_ASSERT( tr->get_result().size() == 1 );
            TEST_ASSERT( tr->get_result().empty() );
         }
         TEST_ASSERT( pool->empty() );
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
            set_mode( *tr );
            TEST_ASSERT( tr->get_result().size() == 1 );
            TEST_ASSERT( tr->get_result().empty() );
            TEST_ASSERT( tr->execute( "SELECT generate_series(1, 3)" ).size() == 3 );
         }
         TEST_ASSERT( pool->size() == 1 );
      };
      check_pooled_mode( []( auto& tr ) { tr.set_single_row_mode(); } );
      check_pooled_mode( []( auto& tr ) { tr.set_chunk_mode( 2 ); } );

      {
         const auto pl = connection->pipeline();
         pl->send( "SET application_name TO DEFAULT" );
         pl->sync();
         TEST_THROWS( connection->prepare( "pipeline_prepare", "SELECT 42" ) );
         try {
            (void)connection->describe( "pipeline_prepare" );
            TEST_FAILED;
         }
         catch( const std::logic_error& ) {
         }
         try {
            connection->deallocate( "pipeline_prepare" );
            TEST_FAILED;
         }
         catch( const std::logic_error& ) {
         }
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         pl->consume_sync();
         pl->finish();

         const auto pipeline_prepare = connection->prepare( "pipeline_prepare", "SELECT 42" );
         TEST_ASSERT( connection->execute( pipeline_prepare ).as< int >() == 42 );
         connection->deallocate( pipeline_prepare );
      }
      {
         const auto pl = connection->pipeline();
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

      {
         const auto tr = connection->transaction();
         const auto pl = tr->pipeline();
         pl->send( "SELECT 42" );
         pl->sync();
         reject( [ & ] { pl->finish(); } );
         TEST_THROWS( tr->execute( "SELECT 1" ) );
         TEST_ASSERT( pl->get_result().as< int >() == 42 );
         pl->consume_sync();
         pl->finish();
         pl->finish();
         TEST_ASSERT( tr->execute( "SELECT 1" ).as< int >() == 1 );
         tr->commit();
         const auto next = connection->pipeline();
         next->sync();
         TEST_THROWS( pl->sync() );
         TEST_THROWS( pl->consume_sync() );
         next->consume_sync();
      }
      {
         const auto pool = tao::pq::connection_pool::create( connection_string );
         {
            const auto c = pool->connection();
            const auto pl = c->pipeline();
            pl->send( "SELECT 42" );
            pl->sync();
            reject( [ & ] { c->exit_pipeline_mode(); } );
            reject( [ & ] { pl->consume_sync(); } );
            TEST_ASSERT( pl->get_result().as< int >() == 42 );
            pl->consume_sync();
         }
         TEST_ASSERT( pool->size() == 1 );
         {
            const auto c = pool->connection();
            {
               const auto pl = c->pipeline();
               pl->send( "SELECT 42" );
               reject( [ & ] { c->exit_pipeline_mode(); } );
               reject( [ & ] { pl->consume_sync(); } );
            }
            TEST_ASSERT( !c->is_open() );
         }
         TEST_ASSERT( pool->empty() );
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
         TEST_ASSERT( pool->empty() );
         pool->connection()->enter_pipeline_mode();
         TEST_ASSERT( pool->empty() );
      }

      {
         const auto closed = tao::pq::connection::create( connection_string );
         const auto tr = closed->direct();
         closed->close();
         reject< tao::pq::connection_error >( [ & ] { closed->enter_pipeline_mode(); } );
         reject< tao::pq::connection_error >( [ & ] { closed->exit_pipeline_mode(); } );
         reject< tao::pq::connection_error >( [ & ] { closed->pipeline_sync(); } );
         reject< tao::pq::connection_error >( [ & ] { tr->consume_pipeline_sync(); } );
      }

      connection->exit_pipeline_mode();
      TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

      connection->enter_pipeline_mode();
      TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::on );

      connection->exit_pipeline_mode();
      TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

      {
         auto tr = connection->direct();
         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

         connection->enter_pipeline_mode();
         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::on );

         tr->send( "SELECT 42" );
         tr->send( "SELECT 1234" );
         connection->pipeline_sync();

         TEST_ASSERT( tr->get_result().as< int >() == 42 );

         tr->send( "SELECT 1701" );
         connection->pipeline_sync();

         TEST_ASSERT( tr->get_result().as< int >() == 1234 );
         tr->consume_pipeline_sync();

         TEST_ASSERT( tr->get_result().as< int >() == 1701 );
         tr->consume_pipeline_sync();

         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::on );
         connection->exit_pipeline_mode();
         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

         tr->commit();
      }

      {
         auto tr = connection->transaction();
         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

         connection->enter_pipeline_mode();
         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::on );

         tr->send( "SELECT 42" );
         tr->send( "SELECT 1234" );
         connection->pipeline_sync();

         TEST_ASSERT( tr->get_result().as< int >() == 42 );

         tr->send( "SELECT 1701" );
         connection->pipeline_sync();

         TEST_ASSERT( tr->get_result().as< int >() == 1234 );
         tr->consume_pipeline_sync();

         TEST_ASSERT( tr->get_result().as< int >() == 1701 );
         tr->consume_pipeline_sync();

         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::on );
         connection->exit_pipeline_mode();
         TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

         tr->commit();
      }

      {
         auto pl = connection->pipeline();

         pl->send( "SELECT 42" );
         pl->send( "SELECT 1234" );
         pl->sync();

         TEST_ASSERT( pl->get_result().as< int >() == 42 );

         pl->send( "SELECT 1701" );
         pl->sync();

         TEST_ASSERT( pl->get_result().as< int >() == 1234 );
         pl->consume_sync();

         TEST_ASSERT( pl->get_result().as< int >() == 1701 );
         pl->consume_sync();

         pl->finish();
      }

      {
         const auto tr = connection->transaction();
         auto pl = tr->pipeline();

         pl->send( "SELECT 42" );
         pl->send( "SELECT 1234" );
         pl->sync();

         TEST_ASSERT( pl->get_result().as< int >() == 42 );

         pl->send( "SELECT 1701" );
         pl->sync();

         TEST_ASSERT( pl->get_result().as< int >() == 1234 );
         pl->consume_sync();

         TEST_ASSERT( pl->get_result().as< int >() == 1701 );
         pl->consume_sync();

         pl->finish();
         TEST_ASSERT( connection->transaction_status() == tao::pq::transaction_status::in_transaction );
         tr->rollback();
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_pipeline_mode" );
         connection->execute( "CREATE TABLE tao_pipeline_mode ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

         const auto insert_user = connection->prepare( "insert_user", "INSERT INTO tao_pipeline_mode ( name, age ) VALUES ( $1, $2 )" );

         auto pl = connection->pipeline();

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

         pl->set_single_row_mode();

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
            pl->set_single_row_mode();
            for( const int age : { 29, 41, 42 } ) {
               const auto row = pl->get_result();
               TEST_ASSERT( row.status() == tao::pq::result_status::single_tuple );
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

      {
         int notifications = 0;
         connection->set_notification_handler( "taopq_pipeline", [ & ]( const char* ) { ++notifications; } );
         connection->listen( "taopq_pipeline" );
         auto pl = connection->pipeline();
         pl->send( "NOTIFY taopq_pipeline" );
         pl->sync();
         pl->send( "SELECT generate_series(1, 3)" );
         pl->sync();
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         pl->consume_sync();
         TEST_ASSERT( notifications == 1 );
         pl->set_chunk_mode( 2 );
         TEST_ASSERT( pl->get_result().size() == 2 );
         TEST_ASSERT( pl->get_result().size() == 1 );
         TEST_ASSERT( pl->get_result().empty() );
         pl->consume_sync();
         pl->finish();
         connection->unlisten( "taopq_pipeline" );
         connection->reset_notification_handler( "taopq_pipeline" );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
