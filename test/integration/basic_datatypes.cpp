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

      const auto result = my_connection->execute( "SELECT * FROM tao_basic_datatypes_test" )[ 0 ][ 0 ].as< tao::pq::binary >();
      TEST_ASSERT( tao::pq::internal::compare( result, t ) );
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

      check_null( "REAL" );
      check< float >( "REAL", std::numeric_limits< float >::lowest() );
      check_null( "REAL" );
      check< float >( "REAL", -1e37F );
      check< float >( "REAL", -1.25F );
      check< float >( "REAL", -1.F );
      check< float >( "REAL", -0.25F );
      check< float >( "REAL", -1e-37F );
      check< float >( "REAL", 0.F );
      check< float >( "REAL", std::numeric_limits< float >::min() );
      check< float >( "REAL", 1e-37F );
      {
         float value = 0.123456F;
         for( int i = 0; i < 32; ++i ) {
            check< float >( "REAL", value );
            value = std::nextafterf( value, 1 );
         }
      }
      check< float >( "REAL", 0.25F );
      check< float >( "REAL", 1.F );
      check< float >( "REAL", 1.F + std::numeric_limits< float >::epsilon() );
      check< float >( "REAL", 1.25F );
      check< float >( "REAL", 1e37F );
      check< float >( "REAL", std::numeric_limits< float >::max() );
      check< float >( "REAL", std::numeric_limits< float >::infinity() );
      check< float >( "REAL", -std::numeric_limits< float >::infinity() );
      check< float >( "REAL", std::numeric_limits< float >::quiet_NaN() );

      check_null( "DOUBLE PRECISION" );
      check< double >( "DOUBLE PRECISION", std::numeric_limits< double >::lowest() );
      check_null( "DOUBLE PRECISION" );
      check< double >( "DOUBLE PRECISION", -1e308 );
      check< double >( "DOUBLE PRECISION", -1.25 );
      check< double >( "DOUBLE PRECISION", -1 );
      check< double >( "DOUBLE PRECISION", -0.25 );
      check< double >( "DOUBLE PRECISION", -1e-307 );
      check< double >( "DOUBLE PRECISION", 0 );
      check< double >( "DOUBLE PRECISION", std::numeric_limits< double >::min() );
      check< double >( "DOUBLE PRECISION", 1e-307 );
      {
         double value = 0.123456789012345;
         for( int i = 0; i < 32; ++i ) {
            check< double >( "DOUBLE PRECISION", value );
            value = std::nextafter( value, 1 );
         }
      }
      check< double >( "DOUBLE PRECISION", 0.25 );
      check< double >( "DOUBLE PRECISION", 1 );
      check< double >( "DOUBLE PRECISION", 1 + std::numeric_limits< double >::epsilon() );
      check< double >( "DOUBLE PRECISION", 1.25 );
      check< double >( "DOUBLE PRECISION", 1e308 );
      check< double >( "DOUBLE PRECISION", std::numeric_limits< double >::max() );
      check< double >( "DOUBLE PRECISION", std::numeric_limits< double >::infinity() );
      check< double >( "DOUBLE PRECISION", -std::numeric_limits< double >::infinity() );
      check< double >( "DOUBLE PRECISION", std::numeric_limits< double >::quiet_NaN() );

      // GCC 15 failed NUMERIC and TEXT round trips for the smallest normal float,
      // long double extrema and adjacent long double values.
      check_null( "NUMERIC" );
      check< float >( "NUMERIC", std::numeric_limits< float >::lowest() );
      check< float >( "NUMERIC", -1e37F );
      check< float >( "NUMERIC", -1.25F );
      check< float >( "NUMERIC", -1.F );
      check< float >( "NUMERIC", -0.25F );
      check< float >( "NUMERIC", -1e-37F );
      check< float >( "NUMERIC", 0.F );
      check< float >( "NUMERIC", 1e-37F );
      {
         float value = 0.123456F;
         for( int i = 0; i < 32; ++i ) {
            check< float >( "NUMERIC", value );
            value = std::nextafterf( value, 1 );
         }
      }
      check< float >( "NUMERIC", 0.25F );
      check< float >( "NUMERIC", 1.F );
      check< float >( "NUMERIC", 1.F + std::numeric_limits< float >::epsilon() );
      check< float >( "NUMERIC", 1.25F );
      check< float >( "NUMERIC", 1e37F );
      check< float >( "NUMERIC", std::numeric_limits< float >::max() );
      check< float >( "NUMERIC", std::numeric_limits< float >::quiet_NaN() );

      check< double >( "NUMERIC", std::numeric_limits< double >::lowest() );
      check< double >( "NUMERIC", -1e308 );
      check< double >( "NUMERIC", -1.25 );
      check< double >( "NUMERIC", -1 );
      check< double >( "NUMERIC", -0.25 );
      check< double >( "NUMERIC", -1e-307 );
      check< double >( "NUMERIC", 0 );
      check< double >( "NUMERIC", std::numeric_limits< double >::min() );
      check< double >( "NUMERIC", 1e-307 );
      {
         double value = 0.123456789012345;
         for( int i = 0; i < 32; ++i ) {
            check< double >( "NUMERIC", value );
            value = std::nextafter( value, 1 );
         }
      }
      check< double >( "NUMERIC", 0.25 );
      check< double >( "NUMERIC", 1 );
      check< double >( "NUMERIC", 1 + std::numeric_limits< double >::epsilon() );
      check< double >( "NUMERIC", 1.25 );
      check< double >( "NUMERIC", 1e308 );
      check< double >( "NUMERIC", std::numeric_limits< double >::max() );
      check< double >( "NUMERIC", std::numeric_limits< double >::quiet_NaN() );

      check< long double >( "NUMERIC", -1e308L );
      check< long double >( "NUMERIC", -1.25L );
      check< long double >( "NUMERIC", -1L );
      check< long double >( "NUMERIC", -0.25L );
      check< long double >( "NUMERIC", -1e-307L );
      check< long double >( "NUMERIC", 0 );
      check< long double >( "NUMERIC", 1e-307L );
      check< long double >( "NUMERIC", 0.25L );
      check< long double >( "NUMERIC", 1L );
      check< long double >( "NUMERIC", 1e-307L );
      check< long double >( "NUMERIC", 1.25L );
      check< long double >( "NUMERIC", 1e308L );
      check< long double >( "NUMERIC", std::numeric_limits< long double >::quiet_NaN() );

      check_null( "TEXT" );
      check< float >( "TEXT", std::numeric_limits< float >::lowest() );
      check_null( "TEXT" );
      check< float >( "TEXT", -1e37F );
      check< float >( "TEXT", -1.25F );
      check< float >( "TEXT", -1.F );
      check< float >( "TEXT", -0.25F );
      check< float >( "TEXT", -1e-37F );
      check< float >( "TEXT", 0.F );
      check< float >( "TEXT", 1e-37F );
      {
         float value = 0.123456F;
         for( int i = 0; i < 32; ++i ) {
            check< float >( "TEXT", value );
            value = std::nextafterf( value, 1 );
         }
      }
      check< float >( "TEXT", 0.25F );
      check< float >( "TEXT", 1.F );
      check< float >( "TEXT", 1.F + std::numeric_limits< float >::epsilon() );
      check< float >( "TEXT", 1.25F );
      check< float >( "TEXT", 1e37F );
      check< float >( "TEXT", std::numeric_limits< float >::max() );
      check< float >( "TEXT", std::numeric_limits< float >::infinity() );
      check< float >( "TEXT", -std::numeric_limits< float >::infinity() );
      check< float >( "TEXT", std::numeric_limits< float >::quiet_NaN() );

      check< double >( "TEXT", std::numeric_limits< double >::lowest() );
      check< double >( "TEXT", -1e308 );
      check< double >( "TEXT", -1.25 );
      check< double >( "TEXT", -1 );
      check< double >( "TEXT", -0.25 );
      check< double >( "TEXT", -1e-307 );
      check< double >( "TEXT", 0 );
      check< double >( "TEXT", std::numeric_limits< double >::min() );
      check< double >( "TEXT", 1e-307 );
      {
         double value = 0.123456789012345;
         for( int i = 0; i < 32; ++i ) {
            check< double >( "TEXT", value );
            value = std::nextafter( value, 1 );
         }
      }
      check< double >( "TEXT", 0.25 );
      check< double >( "TEXT", 1 );
      check< double >( "TEXT", 1 + std::numeric_limits< double >::epsilon() );
      check< double >( "TEXT", 1.25 );
      check< double >( "TEXT", 1e308 );
      check< double >( "TEXT", std::numeric_limits< double >::max() );
      check< double >( "TEXT", std::numeric_limits< double >::infinity() );
      check< double >( "TEXT", -std::numeric_limits< double >::infinity() );
      check< double >( "TEXT", std::numeric_limits< double >::quiet_NaN() );

      check< long double >( "TEXT", -1e308L );
      check< long double >( "TEXT", -1.25L );
      check< long double >( "TEXT", -1.L );
      check< long double >( "TEXT", -0.25L );
      check< long double >( "TEXT", -1e-307L );
      check< long double >( "TEXT", 0 );
      check< long double >( "TEXT", 1e-307L );
      check< long double >( "TEXT", 0.25L );
      check< long double >( "TEXT", 1.L );
      check< long double >( "TEXT", 1e-307L );
      check< long double >( "TEXT", 1.25L );
      check< long double >( "TEXT", 1e308L );
      check< long double >( "TEXT", std::numeric_limits< long double >::infinity() );
      check< long double >( "TEXT", -std::numeric_limits< long double >::infinity() );
      check< long double >( "TEXT", std::numeric_limits< long double >::quiet_NaN() );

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
