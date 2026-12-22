// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   static_assert( std::derived_from< tao::pq::commit_rolled_back, tao::pq::error > );
   static_assert( !std::derived_from< tao::pq::commit_rolled_back, tao::pq::sql_error > );

   template< typename Connection, typename Transaction >
   void check_nested( const std::shared_ptr< Connection >& connection, const std::shared_ptr< Transaction >& tr )
   {
      TEST_THROWS( connection->direct() );
      TEST_THROWS( connection->transaction() );
      TEST_EXECUTE( tr->execute( "SELECT 42" ) );
      {
         const auto tr2 = tr->subtransaction();
         TEST_THROWS( tr->commit() );
         TEST_THROWS( connection->direct() );
         TEST_THROWS( tr->subtransaction() );
         TEST_EXECUTE( tr2->execute( "SELECT 42" ) );
         {
            const auto tr3 = tr2->subtransaction();
            TEST_THROWS( tr2->rollback() );
            TEST_THROWS( tr->execute( "SELECT 42" ) );
            TEST_THROWS( tr2->subtransaction() );
            TEST_EXECUTE( tr3->execute( "SELECT 42" ) );
            TEST_THROWS( tr2->execute( "SELECT 42" ) );
            TEST_EXECUTE( tr3->commit() );
            TEST_THROWS( tr3->execute( "SELECT 42" ) );
         }
         TEST_THROWS( tr->execute( "SELECT 42" ) );
         TEST_EXECUTE( tr2->commit() );
         TEST_THROWS( tr2->execute( "SELECT 42" ) );
         TEST_THROWS( tr2->subtransaction() );
         TEST_EXECUTE( std::ignore = tr->subtransaction() );
      }
      tr->execute( "SELECT 42" );
      {
         const auto tr2 = tr->subtransaction();
         TEST_EXECUTE( tr2->execute( "SELECT 42" ) );
         TEST_THROWS( tr->execute( "SELECT 42" ) );
         TEST_EXECUTE( tr2->rollback() );
         TEST_THROWS( tr2->execute( "SELECT 42" ) );
      }
      TEST_EXECUTE( tr->execute( "SELECT 42" ) );
      TEST_EXECUTE( tr->commit() );
      TEST_THROWS( tr->commit() );
      TEST_THROWS( tr->rollback() );
      TEST_THROWS( tr->execute( "SELECT 42" ) );
      TEST_EXECUTE( std::ignore = connection->direct() );
      TEST_EXECUTE( std::ignore = connection->transaction() );
   }

   void check_savepoint_names( const std::string& connection_string )
   {
      std::vector< std::string > commands;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         if( sql.contains( "SAVEPOINT" ) ) {
            commands.emplace_back( sql );
         }
      };
      const auto pool = tao::pq::connection_pool::create( connection_string );
      pool->set_log_handler( log );
      {
         const auto parent = pool->connection()->transaction();
         const auto outer = parent->subtransaction();
         outer->subtransaction()->commit();
         outer->subtransaction()->rollback();
         outer->commit();
         parent->commit();
      }
      // Borrow the same connection again, then create an independent connection.
      const auto first = pool->connection();
      const auto second = pool->connection();
      first->transaction()->subtransaction()->commit();
      second->transaction()->subtransaction()->commit();

      const std::vector< std::string > expected{
         "SAVEPOINT \"TAOPQ_1\"",
         "SAVEPOINT \"TAOPQ_2\"",
         "RELEASE SAVEPOINT \"TAOPQ_2\"",
         "SAVEPOINT \"TAOPQ_3\"",
         "ROLLBACK TO SAVEPOINT \"TAOPQ_3\"",
         "RELEASE SAVEPOINT \"TAOPQ_3\"",
         "RELEASE SAVEPOINT \"TAOPQ_1\"",
         "SAVEPOINT \"TAOPQ_4\"",
         "RELEASE SAVEPOINT \"TAOPQ_4\"",
         "SAVEPOINT \"TAOPQ_1\"",
         "RELEASE SAVEPOINT \"TAOPQ_1\""
      };
      TEST_ASSERT( commands == expected );
   }

   void check_savepoint_lifetime( const std::shared_ptr< tao::pq::connection >& connection )
   {
      const auto parent = connection->transaction();
      std::vector< std::string > commands;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         if( sql.starts_with( "SAVEPOINT " ) || sql.starts_with( "ROLLBACK TO " ) || sql.starts_with( "RELEASE " ) ) {
            commands.emplace_back( sql );
         }
      };
      connection->set_log_handler( log );

      const auto outer = parent->subtransaction();
      TEST_ASSERT( commands.size() == 1 );
      const auto outer_savepoint = commands.front();
      for( int i = 0; i < 4; ++i ) {
         commands.clear();
         {
            const auto inner = outer->subtransaction();
            inner->execute( "INSERT INTO tao_transaction_test VALUES ( 42 )" );
            TEST_THROWS( inner->execute( "SELECT 1 / 0" ) );
            if( i % 2 == 0 ) {
               inner->rollback();
            }
         }
         TEST_ASSERT( commands.size() == 3 );
         TEST_ASSERT( commands[ 0 ] != outer_savepoint );
         TEST_ASSERT( commands[ 1 ] == "ROLLBACK TO " + commands[ 0 ] );
         TEST_ASSERT( commands[ 2 ] == "RELEASE " + commands[ 0 ] );
         TEST_ASSERT( outer->execute( "SELECT * FROM tao_transaction_test" ).empty() );
      }

      commands.clear();
      outer->rollback();
      TEST_ASSERT( commands == std::vector< std::string >{ "ROLLBACK TO " + outer_savepoint, "RELEASE " + outer_savepoint } );
      commands.clear();
      parent->subtransaction()->commit();
      TEST_ASSERT( commands.size() == 2 );
      TEST_ASSERT( commands[ 1 ] == "RELEASE " + commands[ 0 ] );
      connection->reset_log_handler();

      // Check the server's state independently of the logged statements.
      TEST_ASSERT( parent->execute( "SELECT 42" ).as< int >() == 42 );
      try {
         parent->execute( "ROLLBACK TO " + outer_savepoint );
         TEST_FAILED;
      }
      catch( const tao::pq::invalid_savepoint_specification& ) {
      }
      parent->rollback();
   }

   void check_savepoint_failures( const std::string& connection_string )
   {
      for( const bool fail_release : { false, true } ) {
         const auto connection = tao::pq::connection::create( connection_string );
         const auto parent = connection->transaction();
         const auto child = parent->subtransaction();
         if( !fail_release ) {
            // Remove the savepoint behind the child's back.
            child->execute( "ROLLBACK" );
            child->execute( "BEGIN" );
         }
         bool releasing = false;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
            releasing = sql.starts_with( "RELEASE SAVEPOINT " );
         };
         connection->set_log_handler( log );
         connection->set_poll_callback( [ &, poll = connection->poll_callback() ]( int socket, bool write, int timeout ) {
            if( releasing ) {
               throw std::runtime_error( "release poll failed" );
            }
            return poll( socket, write, timeout );
         } );
         try {
            child->rollback();
            TEST_FAILED;
         }
         catch( const tao::pq::invalid_savepoint_specification& ) {
            TEST_ASSERT( !fail_release );
         }
         catch( const std::runtime_error& e ) {
            TEST_ASSERT( fail_release && std::string_view( e.what() ) == "release poll failed" );
         }
         TEST_ASSERT( releasing == fail_release );
         TEST_ASSERT( !connection->is_open() );
         TEST_ASSERT( !child->connection() );
      }
   }

   void check_aborted_commit( const std::shared_ptr< tao::pq::transaction >& tr )
   {
      tr->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" );
      TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
      try {
         tr->commit();
         TEST_FAILED;
      }
      catch( const tao::pq::commit_rolled_back& ) {
      }
      TEST_ASSERT( !tr->connection() );
      TEST_THROWS( tr->execute( "SELECT 42" ) );
   }

   void check_rejected_copy( const std::shared_ptr< tao::pq::transaction >& tr )
   {
      try {
         tao::pq::table_reader reader( tr, "COPY tao_transaction_test TO STDOUT" );
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
      }
      try {
         tao::pq::table_writer writer( tr, "COPY tao_transaction_test FROM STDIN" );
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
      }
   }

   void check_abandoned_stream( const std::shared_ptr< tao::pq::connection >& connection, const auto& set_mode )
   {
      const auto start = [ & ]( const auto& tr ) {
         tr->execute( "INSERT INTO tao_transaction_test VALUES ( 42 )" );
         tr->send( "SELECT generate_series(1, 5)" );
         set_mode( tr );
         const auto rows = tr->get_result();
         TEST_ASSERT( rows.size() > 0 && rows.size() < 5 );
      };
      {
         const auto tr = connection->transaction();
         start( tr );
      }
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).empty() );

      const auto parent = connection->transaction();
      parent->execute( "INSERT INTO tao_transaction_test VALUES ( 7 )" );
      {
         const auto child = parent->subtransaction();
         start( child );
      }
      parent->commit();
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).as< int >() == 7 );
      connection->execute( "DELETE FROM tao_transaction_test" );

      const auto tr = connection->direct()->subtransaction();
      start( tr );
      TEST_THROWS( tr->commit() );
      tr->rollback();
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( tr->connection() == nullptr );
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      const auto connection = tao::pq::connection::create( connection_string );

      {
         const auto child = connection->direct()->subtransaction();
         child->commit();
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }
      {
         const auto child = connection->transaction()->subtransaction();
         child->rollback();
         TEST_ASSERT( connection->is_idle() );
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }
      {
         const auto pool = tao::pq::connection_pool::create( connection_string );
         const auto child = pool->connection()->direct()->subtransaction();
         TEST_ASSERT( pool->attached() == 1 );
         child->commit();
         TEST_ASSERT( pool->attached() == 0 );
         TEST_ASSERT( pool->size() == 1 );
      }

      connection->execute( "DROP TABLE IF EXISTS tao_transaction_test" );
      connection->execute( "CREATE TABLE tao_transaction_test ( a INTEGER PRIMARY KEY )" );

      check_savepoint_names( connection_string );
      check_savepoint_lifetime( connection );
      check_savepoint_failures( connection_string );
      check_abandoned_stream( connection, []( const auto& tr ) { tr->set_single_row_mode(); } );
      check_abandoned_stream( connection, []( const auto& tr ) { tr->set_chunk_mode( 2 ); } );
      {
         const auto tr = connection->transaction();
         tr->send( "SELECT 10 / i FROM generate_series(1, 0, -1) i" );
         tr->set_single_row_mode();
         TEST_ASSERT( tr->get_result().as< int >() == 10 );
         tr->rollback();
         TEST_ASSERT( connection->is_idle() );
      }
      {
         const auto c = tao::pq::connection::create( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" ) );
         {
            const auto tr = c->transaction();
            tr->send( "SELECT 1" );
            tr->set_single_row_mode();
            c->set_poll_callback( []( int, bool, int ) -> tao::pq::poll::status { throw std::runtime_error( "poll failed" ); } );
         }
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).empty() );

      {
         const auto parent = connection->transaction();
         const auto child = parent->subtransaction();
         check_rejected_copy( nullptr );
         check_rejected_copy( parent );
         tao::pq::table_writer writer( child, "COPY tao_transaction_test FROM STDIN" );
         check_rejected_copy( child );
         writer.insert( 42 );
         TEST_ASSERT( writer.commit() == 1 );
         tao::pq::table_reader reader( child, "COPY tao_transaction_test TO STDOUT" );
         check_rejected_copy( child );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().as< int >() == 42 );
         TEST_ASSERT( !reader.get_row() );
         child->commit();
         check_rejected_copy( child );
         parent->rollback();
         check_rejected_copy( parent );
      }

      TEST_EXECUTE( connection->execute( "INSERT INTO tao_transaction_test VALUES ( 1 )" ) );  // auto-commit
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 1 );

      TEST_EXECUTE( connection->direct()->execute( "INSERT INTO tao_transaction_test VALUES ( 2 )" ) );  // auto-commit
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_EXECUTE( connection->transaction()->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );  // not committed
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_EXECUTE( connection->direct()->subtransaction()->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );  // not committed
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_EXECUTE( connection->transaction()->subtransaction()->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );  // not committed
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_THROWS( connection->transaction( tao::pq::access_mode::read_only )->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );
      TEST_ASSERT( connection->transaction( tao::pq::access_mode::read_only )->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_THROWS_MESSAGE( "THROWS connection->transaction()", const auto tr = connection->transaction(); std::ignore = connection->transaction() );
      TEST_THROWS_MESSAGE( "THROWS connection->direct()", const auto tr = connection->transaction(); std::ignore = connection->direct() );
      TEST_THROWS_MESSAGE( "THROWS connection->transaction()", const auto tr = connection->direct(); std::ignore = connection->transaction() );
      TEST_THROWS_MESSAGE( "THROWS connection->direct()", const auto tr = connection->direct(); std::ignore = connection->direct() );

      TEST_THROWS_MESSAGE( "THROWS tr->subtransaction()", const auto tr = connection->transaction(); const auto st = tr->subtransaction(); std::ignore = tr->subtransaction() );
      TEST_THROWS_MESSAGE( "THROWS tr->subtransaction()", const auto tr = connection->direct(); const auto st = tr->subtransaction(); std::ignore = tr->subtransaction() );

      TEST_EXECUTE( std::ignore = connection->direct() );
      TEST_EXECUTE( connection->direct()->commit() );
      TEST_EXECUTE( connection->direct()->rollback() );

      TEST_EXECUTE( std::ignore = connection->direct()->subtransaction() );
      TEST_EXECUTE( connection->direct()->subtransaction()->commit() );
      TEST_EXECUTE( connection->direct()->subtransaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->direct()->subtransaction()->subtransaction() );
      TEST_EXECUTE( connection->direct()->subtransaction()->subtransaction()->commit() );
      TEST_EXECUTE( connection->direct()->subtransaction()->subtransaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->transaction() );
      TEST_EXECUTE( connection->transaction()->commit() );
      TEST_EXECUTE( connection->transaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->transaction()->subtransaction() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->commit() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->transaction()->subtransaction()->subtransaction() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->subtransaction()->commit() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->subtransaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->transaction( tao::pq::isolation_level::serializable ) );
      TEST_EXECUTE( std::ignore = connection->transaction( tao::pq::isolation_level::repeatable_read ) );
      TEST_EXECUTE( std::ignore = connection->transaction( tao::pq::isolation_level::read_committed ) );
      TEST_EXECUTE( std::ignore = connection->transaction( tao::pq::isolation_level::read_uncommitted ) );

      TEST_EXECUTE( std::ignore = connection->transaction( tao::pq::access_mode::read_write ) );
      TEST_EXECUTE( std::ignore = connection->transaction( tao::pq::access_mode::read_only ) );

      TEST_EXECUTE( check_nested( connection, connection->direct() ) );
      TEST_EXECUTE( check_nested( connection, connection->transaction() ) );

      TEST_EXECUTE( check_aborted_commit( connection->transaction() ) );
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test WHERE a = 3" ).empty() );
      TEST_EXECUTE( check_aborted_commit( connection->direct()->subtransaction() ) );
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test WHERE a = 3" ).empty() );

      // An SQL error raised by COMMIT retains its SQLSTATE-specific exception.
      {
         connection->execute( "CREATE TEMP TABLE deferred_test ( a INTEGER CONSTRAINT deferred_key UNIQUE DEFERRABLE INITIALLY DEFERRED )" );
         const auto tr = connection->transaction();
         tr->execute( "INSERT INTO deferred_test VALUES ( 1 ), ( 1 )" );
         try {
            tr->commit();
            TEST_FAILED;
         }
         catch( const tao::pq::unique_violation& e ) {
            TEST_ASSERT( e.sqlstate == "23505" );
            TEST_ASSERT( e.diagnostics.table_name() == "deferred_test" );
            TEST_ASSERT( e.diagnostics.constraint_name() == "deferred_key" );
            TEST_ASSERT( e.diagnostics.detail() );
         }
         TEST_ASSERT( connection->is_idle() );
         TEST_ASSERT( connection->execute( "SELECT * FROM deferred_test" ).empty() );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
