// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifdef _WIN32
auto main() -> int {}
#else

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cmath>
#include <limits>
#include <string_view>

#include <tao/pq/exception.hpp>
#include <tao/pq/result_traits.hpp>

namespace
{
   template< typename T >
   void check_failure( const char* input, const std::string_view type, const std::string_view reason )
   {
      try {
         (void)tao::pq::result_traits< T >::from( input );
         TEST_FAILED;
      }
      catch( const tao::pq::conversion_error& e ) {
         const std::string_view message( e.what() );
         TEST_ASSERT( message.contains( type ) && message.contains( input ) && message.ends_with( reason ) );
      }
   }

   void reject_floating_point( const char* input, const std::string_view reason = "invalid number" )
   {
      check_failure< float >( input, "float", reason );
      check_failure< double >( input, "double", reason );
      check_failure< long double >( input, "long double", reason );
   }

   void run()
   {
      using float_traits = tao::pq::result_traits< float >;

      // These decimals round to nonzero values even when strtof sets ERANGE.
      TEST_ASSERT( float_traits::from( "1.17549435e-38" ) == std::numeric_limits< float >::min() );
      TEST_ASSERT( float_traits::from( "1e-45" ) == std::numeric_limits< float >::denorm_min() );
      TEST_ASSERT( float_traits::from( "-1e-45" ) == -std::numeric_limits< float >::denorm_min() );
      reject_floating_point( "1e-45x", "trailing characters" );

      TEST_ASSERT( float_traits::from( "0" ) == 0 );
      TEST_ASSERT( float_traits::from( "1" ) == 1 );
      TEST_ASSERT( float_traits::from( "00" ) == 0 );
      TEST_ASSERT( float_traits::from( "01" ) == 1 );
      TEST_ASSERT( float_traits::from( "0." ) == 0 );
      TEST_ASSERT( float_traits::from( "1." ) == 1 );
      TEST_ASSERT( float_traits::from( "0.0" ) == 0 );
      TEST_ASSERT( float_traits::from( "1.0" ) == 1 );
      TEST_ASSERT( float_traits::from( "0.5" ) == .5 );
      TEST_ASSERT( float_traits::from( ".5" ) == .5 );
      TEST_ASSERT( float_traits::from( ".25" ) == .25 );
      TEST_ASSERT( float_traits::from( ".125" ) == .125 );
      TEST_ASSERT( float_traits::from( ".0625" ) == .0625 );
      TEST_ASSERT( float_traits::from( ".4375" ) == .4375 );

      TEST_ASSERT( float_traits::from( "-0" ) == 0 );
      TEST_ASSERT( float_traits::from( "-1" ) == -1 );
      TEST_ASSERT( float_traits::from( "-00" ) == 0 );
      TEST_ASSERT( float_traits::from( "-01" ) == -1 );
      TEST_ASSERT( float_traits::from( "-0." ) == 0 );
      TEST_ASSERT( float_traits::from( "-1." ) == -1 );
      TEST_ASSERT( float_traits::from( "-0.0" ) == 0 );
      TEST_ASSERT( float_traits::from( "-1.0" ) == -1 );
      TEST_ASSERT( float_traits::from( "-0.5" ) == -.5 );
      TEST_ASSERT( float_traits::from( "-.5" ) == -.5 );
      TEST_ASSERT( float_traits::from( "-.25" ) == -.25 );
      TEST_ASSERT( float_traits::from( "-.125" ) == -.125 );
      TEST_ASSERT( float_traits::from( "-.0625" ) == -.0625 );
      TEST_ASSERT( float_traits::from( "-.4375" ) == -.4375 );

      TEST_ASSERT( float_traits::from( "3.1415927410125732421875" ) == 3.1415927410125732421875 );
      TEST_ASSERT( tao::pq::result_traits< double >::from( "3.1415927410125732421875" ) == 3.1415927410125732421875 );
      TEST_ASSERT( tao::pq::result_traits< long double >::from( "3.1415927410125732421875" ) == 3.1415927410125732421875 );

      TEST_ASSERT( float_traits::from( "0000000000000000000000000000000000000.0000000000000000000000000000000000000" ) == 0 );
      TEST_ASSERT( float_traits::from( "0000000000000000000000000000000000001.0000000000000000000000000000000000000" ) == 1 );

      TEST_ASSERT( std::isinf( float_traits::from( "inf" ) ) );
      TEST_ASSERT( std::isinf( float_traits::from( "INF" ) ) );
      TEST_ASSERT( std::isinf( float_traits::from( "infinity" ) ) );
      TEST_ASSERT( std::isinf( float_traits::from( "INFINITY" ) ) );
      TEST_ASSERT( std::isinf( float_traits::from( "-inf" ) ) );
      TEST_ASSERT( std::isinf( float_traits::from( "-INF" ) ) );
      TEST_ASSERT( std::isinf( float_traits::from( "-infinity" ) ) );
      TEST_ASSERT( std::isinf( float_traits::from( "-INFINITY" ) ) );
      TEST_ASSERT( std::isnan( float_traits::from( "nan" ) ) );
      TEST_ASSERT( std::isnan( float_traits::from( "NaN" ) ) );
      TEST_ASSERT( std::isnan( float_traits::from( "NAN" ) ) );

      TEST_ASSERT( float_traits::from( "inf" ) > 0 );
      TEST_ASSERT( float_traits::from( "-inf" ) < 0 );

      reject_floating_point( "" );
      reject_floating_point( " " );
      reject_floating_point( "+" );
      reject_floating_point( "-" );
      reject_floating_point( " 0" );
      reject_floating_point( "0 ", "trailing characters" );
      reject_floating_point( "0x", "unexpected hexadecimal prefix" );
      reject_floating_point( " 1" );
      reject_floating_point( "1 ", "trailing characters" );

      reject_floating_point( "1e10000", "number out of range" );
      reject_floating_point( "-1e10000", "number out of range" );
      reject_floating_point( "1e-10000", "number out of range" );
      reject_floating_point( "-1e-10000", "number out of range" );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}

#endif
