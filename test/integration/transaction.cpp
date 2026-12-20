// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <tuple>

#include <tao/pq.hpp>

namespace
{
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

   void check_aborted_commit( const std::shared_ptr< tao::pq::transaction >& tr )
   {
      tr->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" );
      TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
      try {
         tr->commit();
         TEST_FAILED;
      }
      catch( const tao::pq::error& ) {
      }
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

      check_abandoned_stream( connection, []( const auto& tr ) { tr->set_single_row_mode(); } );
#if defined( LIBPQ_HAS_CHUNK_MODE )
      check_abandoned_stream( connection, []( const auto& tr ) { tr->set_chunk_mode( 2 ); } );
#endif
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
