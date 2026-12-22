// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <tao/pq.hpp>

namespace
{
   template< typename... As >
   concept can_insert = requires( tao::pq::table_writer& writer, As&&... as ) {
      writer.insert( std::forward< As >( as )... );
   };

   static_assert( can_insert< int > );
   static_assert( can_insert< int, const std::string&, std::optional< double > > );
   static_assert( can_insert< std::tuple< int, std::string > > );
   static_assert( !can_insert<> );
   static_assert( !can_insert< tao::pq::parameter<> > );
   static_assert( !can_insert< tao::pq::parameter< 2 >& > );
   static_assert( !can_insert< int, const tao::pq::parameter< 2 >&, int > );

   struct copy_format_failure
   {};

   struct buffer_probe
   {
      std::size_t& capacity;
   };

}  // namespace

template<>
struct tao::pq::parameter_traits< buffer_probe >
   : tao::pq::parameter_traits< std::string_view >
{
   std::size_t& capacity;

   explicit parameter_traits( const buffer_probe& probe )
      : tao::pq::parameter_traits< std::string_view >( "partial" ),
        capacity( probe.capacity )
   {}

   template< std::size_t I >
   void copy_to( std::string& data ) const
   {
      capacity = data.capacity();
      data += "partial";
      throw copy_format_failure{};
   }
};

namespace
{
   constexpr std::size_t chunk_size = 1024 * 1024;

   void test_copy_chunks( const std::shared_ptr< tao::pq::connection >& connection )
   {
      connection->execute( "CREATE TEMP TABLE copy_chunks ( value TEXT )" );
      std::vector< std::size_t > accepted;
      std::size_t requested = 0;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.put_copy_data.before = [ & ]( auto&, const std::size_t size ) {
         TEST_ASSERT( size > 0 && size <= chunk_size );
         requested = size;
      };
      log->connection.put_copy_data.result = [ & ]( auto&, const int result ) {
         if( result == 1 ) {
            accepted.push_back( requested );
         }
      };
      connection->set_log_handler( log );

      const std::string exact( chunk_size - 1, 'a' );
      const std::string split( chunk_size, 'b' );
      const std::string large = std::string( chunk_size - 1, 'c' ) + '\t' + std::string( chunk_size, 'd' );
      tao::pq::table_writer writer( connection->direct(), "COPY copy_chunks FROM STDIN" );
      writer.insert_raw( {} );
      writer.insert_raw( "\n" );
      writer.insert_raw( exact + '\n' );
      writer.insert_raw( split + '\n' );
      writer.insert( large );  // The escape sequence for the tab crosses a chunk boundary.
      TEST_ASSERT( writer.commit() == 4 );
      connection->reset_log_handler();
      TEST_ASSERT( accepted == std::vector< std::size_t >{ 1, chunk_size, chunk_size, 1, chunk_size, chunk_size, 2 } );

      const auto rows = connection->execute( "SELECT value FROM copy_chunks ORDER BY octet_length(value)" );
      TEST_ASSERT( rows[ 0 ].as< std::string_view >().empty() );
      TEST_ASSERT( rows[ 1 ].as< std::string_view >() == exact );
      TEST_ASSERT( rows[ 2 ].as< std::string_view >() == split );
      TEST_ASSERT( rows[ 3 ].as< std::string_view >() == large );
   }

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" ) );
      test_copy_chunks( connection );
      connection->execute( "DROP TABLE IF EXISTS tao_table_writer_test" );
      connection->execute( "CREATE TABLE tao_table_writer_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );

      {
         const auto tr = connection->transaction();
         tao::pq::table_writer writer( tr, "COPY tao_table_writer_test ( a, c ) FROM STDIN" );
         const std::string large( 4096, 'x' );
         writer.insert( 1, large );
         std::size_t capacity = 0;
         try {
            writer.insert( 2, buffer_probe{ capacity } );
            TEST_FAILED;
         }
         catch( const copy_format_failure& ) {
         }
         TEST_ASSERT( capacity >= large.size() );
         writer.insert( 3, "short" );
         writer.insert_raw( "4\traw\n" );
         writer.insert( 5, "" );
         TEST_ASSERT( writer.commit() == 4 );
         const auto rows = tr->execute( "SELECT c FROM tao_table_writer_test ORDER BY a" );
         TEST_ASSERT( rows[ 0 ].as< std::string >() == large );
         TEST_ASSERT( rows[ 1 ].as< std::string >() == "short" );
         TEST_ASSERT( rows[ 2 ].as< std::string >() == "raw" );
         TEST_ASSERT( rows[ 3 ].as< std::string >().empty() );
         tr->rollback();
      }

      tao::pq::table_writer tw( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
      TEST_THROWS( connection->direct() );
      for( unsigned n = 0; n < 100000; ++n ) {
         tw.insert( n, n + 23.45, "EUR" );
      }

      tw.insert( std::tuple( 123456, tao::pq::null, "EUR\nUSD\"FOO\\BAR" ) );

      TEST_ASSERT_MESSAGE( "validate reported result size", tw.commit() == 100001 );
      TEST_ASSERT_MESSAGE( "validate actual result size", connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 100001 );

      {
         const auto [ a, b, c ] = connection->execute( "SELECT a, b, c FROM tao_table_writer_test WHERE b IS NULL" ).tuple< unsigned, std::optional< double >, std::optional< std::string > >();

         TEST_ASSERT_MESSAGE( "checking 'a' value", a == 123456 );
         TEST_ASSERT_MESSAGE( "checking 'b' value", !b );
         TEST_ASSERT_MESSAGE( "checking 'c' value", c == "EUR\nUSD\"FOO\\BAR" );
      }

      {
         const auto tr = connection->transaction();
         tao::pq::table_writer writer( tr, "COPY tao_table_writer_test ( a ) FROM STDIN" );
         writer.insert_raw( "invalid integer\n" );
         TEST_THROWS( writer.commit() );
         TEST_THROWS( writer.commit() );
         TEST_THROWS( writer.insert( 42 ) );
         tr->rollback();
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }

      TEST_THROWS( tao::pq::table_writer( connection->direct(), "SELECT 42" ) );
      TEST_THROWS( tao::pq::table_writer( connection->direct(), "" ) );
      TEST_THROWS( tao::pq::table_writer( connection->direct(), "COPY tao_table_writer_test ( a, b, c, d ) FROM STDIN" ) );
      TEST_THROWS( tao::pq::table_writer( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) TO STDOUT" ) );

      TEST_THROWS( connection->execute( "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" ) );

      TEST_THROWS_MESSAGE( "mixed usage test #1", {
         const auto tr = connection->direct();
         const tao::pq::table_writer tw2( tr, "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tr->execute( "SELECT 42" );
      } );

      TEST_THROWS_MESSAGE( "mixed usage test #2", {
         const auto tr = connection->transaction();
         const tao::pq::table_writer tw2( tr, "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tr->execute( "SELECT 42" );
      } );

      connection->execute( "DROP TABLE tao_table_writer_test" );
      connection->execute( "CREATE TABLE tao_table_writer_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tw2.insert_raw( "1\t0\tXXX\n" );
         tw2.commit();
      }
      TEST_ASSERT( connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 1 );
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tw2.insert_raw( "2\t0\tXXX\n" );
      }
      TEST_ASSERT( connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 1 );

      connection->execute( "DROP TABLE tao_table_writer_test" );
      connection->execute( "CREATE TABLE tao_table_writer_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tw2.insert_raw( "3\t0\tXXX\n" );
         PQclear( PQexec( connection->underlying_raw_ptr(), "SELECT 42" ) );
         TEST_THROWS( tw2.commit() );
      }
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         std::vector< int > results;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.put_copy_data.result = [ & ]( auto&, int r ) {
            if( r != 0 ) {
               results.push_back( r );
            }
            if( r == 1 ) {
               // Force COPY to end after the first chunk so the second write fails.
               PQclear( PQexec( connection->underlying_raw_ptr(), "SELECT 42" ) );
            }
         };
         connection->set_log_handler( log );
         TEST_THROWS( tw2.insert_raw( "4\t0\t" + std::string( chunk_size, 'x' ) + '\n' ) );
         connection->reset_log_handler();
         TEST_ASSERT( results == std::vector< int >{ 1, -1 } );
         TEST_THROWS( tw2.insert_raw( "5\t0\tXXX\n" ) );
         try {
            std::ignore = tw2.commit();
            TEST_FAILED;
         }
         catch( const std::logic_error& ) {
            // The writer is already finished, so commit cannot send a COPY end marker.
         }
      }
      TEST_ASSERT( connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 0 );

      connection->execute( "DROP TABLE tao_table_writer_test" );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
