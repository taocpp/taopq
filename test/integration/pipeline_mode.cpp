// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <exception>
#include <iostream>

#include <tao/pq.hpp>
#include <tao/pq/internal/unreachable.hpp>

namespace
{
   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );  // NOLINT(clang-analyzer-deadcode.DeadStores)

      // open a connection
      const auto connection = tao::pq::connection::create( connection_string );
      TEST_ASSERT( connection->pipeline_status() == tao::pq::pipeline_status::off );

      TEST_THROWS( connection->pipeline_sync() );

      const auto check_pooled_mode = [ & ]( const auto& set_mode ) {
         const auto pool = tao::pq::connection_pool::create( connection_string );
         {
            const auto tr = pool->connection()->direct();
            tr->send( "SELECT 1" );
            set_mode( *tr );
            TEST_ASSERT( tr->get_result().size() == 1 );
            TEST_ASSERT( tr->get_result().empty() );
         }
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
#if defined( LIBPQ_HAS_CHUNK_MODE )
      check_pooled_mode( []( auto& tr ) { tr.set_chunk_mode( 2 ); } );
#endif

      {
         const auto pl = connection->pipeline();
         pl->send( "SET application_name TO DEFAULT" );
         pl->sync();
         TEST_THROWS( connection->prepare( "pipeline_prepare", "SELECT 42" ) );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         pl->consume_sync();
         pl->finish();

         connection->prepare( "pipeline_prepare", "SELECT 42" );
         TEST_ASSERT( connection->execute( "pipeline_prepare" ).as< int >() == 42 );
         connection->deallocate( "pipeline_prepare" );
      }
      {
         const auto pl = connection->pipeline();
         pl->send( "SELECT 1" );
         pl->sync();
         pl->send( "SELECT 2" );
         pl->sync();
         TEST_ASSERT( pl->get_result().as< int >() == 1 );
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::pipeline_sync );
         TEST_ASSERT( pl->get_result().as< int >() == 2 );
         pl->consume_sync();
         pl->finish();
      }

      {
         const auto tr = connection->transaction();
         const auto pl = tr->pipeline();
         pl->send( "SELECT 42" );
         pl->sync();
         TEST_THROWS( pl->finish() );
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
            {
               const auto pl = c->pipeline();
               pl->send( "SELECT 42" );
            }
            TEST_ASSERT( !c->is_open() );
         }
         TEST_ASSERT( pool->empty() );
         TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
         pool->connection()->enter_pipeline_mode();
         TEST_ASSERT( pool->empty() );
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
         auto pl = connection->transaction()->pipeline();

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
         connection->execute( "DROP TABLE IF EXISTS tao_pipeline_mode" );
         connection->execute( "CREATE TABLE tao_pipeline_mode ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

         connection->prepare( "insert_user", "INSERT INTO tao_pipeline_mode ( name, age ) VALUES ( $1, $2 )" );

         auto pl = connection->pipeline();

         pl->send( "insert_user", "Daniel", 42 );
         pl->send( "insert_user", "Tom", 41 );
         pl->send( "insert_user", "Jerry", 29 );
         pl->sync();

         TEST_ASSERT( pl->get_result().rows_affected() == 1 );  // daniel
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
         connection->listen( "taopq_pipeline", [ & ]( const char* ) { ++notifications; } );
         auto pl = connection->pipeline();
         pl->send( "NOTIFY taopq_pipeline" );
         pl->sync();
         pl->send( "SELECT generate_series(1, 3)" );
         pl->sync();
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         pl->consume_sync();
         TEST_ASSERT( notifications == 1 );
#if defined( LIBPQ_HAS_CHUNK_MODE )
         pl->set_chunk_mode( 2 );
         TEST_ASSERT( pl->get_result().size() == 2 );
         TEST_ASSERT( pl->get_result().size() == 1 );
         TEST_ASSERT( pl->get_result().empty() );
#else
         TEST_ASSERT( pl->get_result().size() == 3 );
#endif
         pl->consume_sync();
         pl->finish();
         connection->unlisten( "taopq_pipeline" );
         connection->reset_notification_handler( "taopq_pipeline" );
      }
   }

}  // namespace

auto main() -> int  // NOLINT(bugprone-exception-escape)
{
   try {
      run();
   }
   // LCOV_EXCL_START
   catch( const std::exception& e ) {
      std::cerr << "exception: " << e.what() << '\n';
      throw;
   }
   catch( ... ) {
      std::cerr << "unknown exception\n";
      throw;
   }
   // LCOV_EXCL_STOP
}
