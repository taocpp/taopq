// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>

#include "utils/compare.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <tao/pq.hpp>

namespace
{
   std::shared_ptr< tao::pq::connection > my_connection;

   auto prepare_datatype( const std::string& datatype ) -> bool
   {
      static std::string last;
      if( datatype == last ) {
         return false;
      }
      last = datatype;
      my_connection->execute( "DROP TABLE IF EXISTS tao_basic_datatypes_test" );
      my_connection->execute( "CREATE TABLE tao_basic_datatypes_test ( a " + datatype + " )" );
      return true;
   }

   void check_null( const std::string& datatype )
   {
      std::cout << "check null: " << datatype << '\n';
      if( prepare_datatype( datatype ) ) {
         TEST_ASSERT( my_connection->execute( "INSERT INTO tao_basic_datatypes_test VALUES ( $1 )", tao::pq::null ).rows_affected() == 1 );
      }
      else {
         TEST_ASSERT( my_connection->execute( "UPDATE tao_basic_datatypes_test SET a=$1", tao::pq::null ).rows_affected() == 1 );
      }
      const auto result = my_connection->execute( "SELECT * FROM tao_basic_datatypes_test" );
      TEST_ASSERT( result[ 0 ][ 0 ].is_null() );
   }

   template< typename T >
   void check( const std::string& datatype, const T& value )
   {
      std::cout << "check: " << datatype << " value: " << value << '\n';
      TEST_ASSERT( !prepare_datatype( datatype ) );
      TEST_ASSERT( my_connection->execute( "UPDATE tao_basic_datatypes_test SET a=$1", value ).rows_affected() == 1 );

      const auto result = my_connection->execute( "SELECT * FROM tao_basic_datatypes_test" );
      const auto actual = result[ 0 ][ 0 ].as< T >();
      if constexpr( std::is_floating_point_v< T > ) {
         if( std::isnan( value ) ) {
            TEST_ASSERT( std::isnan( actual ) );
            return;
         }
      }
      if( actual != value ) {
         // LCOV_EXCL_START
         std::cerr << "Expected " << value << " for " << datatype << ", received " << result.get( 0, 0 ) << '\n';
         TEST_FAILED;
         // LCOV_EXCL_STOP
      }
   }

   template< typename T >
      requires std::is_signed_v< T >
   auto check( const std::string& datatype )
   {
      check_null( datatype );
      check< T >( datatype, std::numeric_limits< T >::min() );
      check_null( datatype );
      check< T >( datatype, -42 );
      check< T >( datatype, -1 );
      check< T >( datatype, 0 );
      check< T >( datatype, 1 );
      check< T >( datatype, 42 );
      check< T >( datatype, std::numeric_limits< T >::max() );
   }

   template< typename T >
      requires std::is_unsigned_v< T >
   auto check( const std::string& datatype )
   {
      check_null( datatype );
      check< T >( datatype, 0 );
      check_null( datatype );
      check< T >( datatype, 1 );
      check< T >( datatype, 42 );
      check< T >( datatype, std::numeric_limits< T >::max() );
   }

   void check_bytea( const auto& t )
   {
      TEST_ASSERT( my_connection->execute( "UPDATE tao_basic_datatypes_test SET a=$1", t ).rows_affected() == 1 );

      const auto rows = my_connection->execute( "SELECT * FROM tao_basic_datatypes_test" );
      const auto result = rows[ 0 ][ 0 ].as< tao::pq::binary >();
      TEST_ASSERT( tao::pq::internal::compare( result, t ) );
   }

   template< typename T >
   void check_floating_point( const std::string& datatype, const T small, T value, const T large )
   {
      using limits = std::numeric_limits< T >;
      check_null( datatype );
      check( datatype, limits::lowest() );
      check_null( datatype );
      check( datatype, -large );
      check( datatype, T( -1.25 ) );
      check( datatype, T( -1 ) );
      check( datatype, T( -0.25 ) );
      check( datatype, -small );
      check( datatype, -limits::min() );
      check( datatype, -limits::denorm_min() );
      check( datatype, T( 0 ) );
      check( datatype, limits::denorm_min() );
      check( datatype, limits::min() );
      check( datatype, small );
      for( int i = 0; i < 32; ++i ) {
         check( datatype, value );
         value = std::nextafter( value, T( 1 ) );
      }
      check( datatype, T( 0.25 ) );
      check( datatype, T( 1 ) );
      check( datatype, T( 1 ) + limits::epsilon() );
      check( datatype, T( 1.25 ) );
      check( datatype, large );
      check( datatype, limits::max() );
      if( datatype != "NUMERIC" ) {
         check( datatype, limits::infinity() );
         check( datatype, -limits::infinity() );
      }
      check( datatype, limits::quiet_NaN() );
   }

   void run()
   {
      my_connection = tao::pq::connection::create( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" ) );
      my_connection->set_timeout( std::chrono::seconds( 1 ) );

      check_null( "BOOLEAN" );
      check< bool >( "BOOLEAN", true );
      check_null( "BOOLEAN" );
      check< bool >( "BOOLEAN", false );

      // single characters in PostgreSQL are stored in a column of type "char", note the quotes are part of the type's name!
      check_null( "\"char\"" );
      check< char >( "\"char\"", 'a' );
      check_null( "\"char\"" );
      check< char >( "\"char\"", 'z' );
      check< char >( "\"char\"", 'A' );
      check< char >( "\"char\"", 'Z' );
      check< char >( "\"char\"", '0' );
      check< char >( "\"char\"", '9' );
      check< char >( "\"char\"", '$' );
      check< char >( "\"char\"", '%' );
      check< char >( "\"char\"", ' ' );
      check< char >( "\"char\"", '"' );
      check< char >( "\"char\"", '\'' );
      check< char >( "\"char\"", '\\' );
      check< char >( "\"char\"", '\n' );
      check< char >( "\"char\"", '\t' );
      check< char >( "\"char\"", '\x7f' );

      const auto utf8 = my_connection->execute( "SELECT '\xc3\xa9'::text" );
      try {
         (void)utf8.as< char >();
         TEST_FAILED;
      }
      catch( const tao::pq::conversion_error& ) {
         TEST_ASSERT( utf8.as< std::string >() == "\xc3\xa9" );
      }

      check< signed char >( "NUMERIC" );
      check< unsigned char >( "NUMERIC" );
      check< short >( "NUMERIC" );
      check< unsigned short >( "NUMERIC" );
      check< int >( "NUMERIC" );
      check< unsigned >( "NUMERIC" );
      check< long >( "NUMERIC" );
      check< unsigned long >( "NUMERIC" );
      check< long long >( "NUMERIC" );
      check< unsigned long long >( "NUMERIC" );

      // this allows precise floating point values
      my_connection->execute( "SET extra_float_digits=3" );

      check_floating_point( "REAL", 1e-37F, 0.123456F, 1e37F );
      check_floating_point( "DOUBLE PRECISION", 1e-307, 0.123456789012345, 1e308 );
      for( const auto* datatype : { "NUMERIC", "TEXT" } ) {
         check_floating_point( datatype, 1e-37F, 0.123456F, 1e37F );
         check_floating_point( datatype, 1e-307, 0.123456789012345, 1e308 );
         check_floating_point( datatype, 1e-307L, 0.123456789012345L, 1e308L );
      }

      check< std::string >( "TEXT", "" );
      check< std::string >( "TEXT", " " );
      check< std::string >( "TEXT", "abc" );
      check< std::string >( "TEXT", "Hello, world!" );
      check< std::string >( "TEXT", ";" );
      check< std::string >( "TEXT", "\\" );
      check< std::string >( "TEXT", "\"" );
      check< std::string >( "TEXT", "'" );
      check< std::string >( "TEXT", "'; DROP TABLE users; --" );
      check< std::string >( "TEXT", "ä" );
      check< std::string >( "TEXT", "€" );
      check< std::string >( "TEXT", "𝄞" );
      check< std::string >( "TEXT", "äöüÄÖÜß€𝄞" );
      check< std::string >( "TEXT", "ä\tö\nü\1Ä\"Ö;Ü'ß#€𝄞" );

      check_null( "BYTEA" );

      const unsigned char bdata[] = { 'v', 255, 0, 'a', 1, 'b', 0 };

      check_bytea( tao::pq::to_binary( bdata ) );
      check_bytea( tao::pq::to_binary_view( bdata ) );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
