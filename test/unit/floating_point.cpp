// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <string_view>
#include <system_error>

#include <tao/pq/exception.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/result_traits.hpp>

namespace
{
   template< typename T >
   [[nodiscard]] auto same_value( const T a, const T b ) -> bool
   {
      return a == b && std::signbit( a ) == std::signbit( b );
   }

   // Check each direction against taoPQ separately. A paired charconv round trip
   // alone cannot tell us which operation needs a fallback.
   template< typename T >
   [[nodiscard]] auto probe_to_chars( const T value ) -> const char*
   {
      char buffer[ 128 ];
      auto* const end = buffer + sizeof( buffer ) - 1;
      constexpr auto precision = std::numeric_limits< T >::max_digits10;
      if constexpr( requires { std::to_chars( buffer, end, value, std::chars_format::general, precision ); } ) {
         const auto [ ptr, ec ] = std::to_chars( buffer, end, value, std::chars_format::general, precision );
         if( ec != std::errc() ) {
            return "failed";
         }
         *ptr = '\0';
         try {
            return same_value( tao::pq::result_traits< T >::from( buffer ), value ) ? nullptr : "inexact";
         }
         catch( const tao::pq::conversion_error& ) {
            return "invalid output";
         }
      }
      return "unavailable";
   }

   template< typename T >
   [[nodiscard]] auto probe_from_chars( const char* text, const T value ) -> const char*
   {
      T parsed{};
      const auto* const end = text + std::strlen( text );
      if constexpr( requires { std::from_chars( text, end, parsed, std::chars_format::general ); } ) {
         const auto [ ptr, ec ] = std::from_chars( text, end, parsed, std::chars_format::general );
         if( ec != std::errc() || ptr != end ) {
            return "failed";
         }
         return same_value( parsed, value ) ? nullptr : "inexact";
      }
      return "unavailable";
   }

   template< typename T >
   void check( const char* name )
   {
      using limits = std::numeric_limits< T >;
      using parameter = tao::pq::parameter_traits< T >;
      using result = tao::pq::result_traits< T >;

      const char* format = nullptr;
      const char* parse = nullptr;
      // The next representable value above one exposes narrowing to double
      // even when both types have the same exponent range.
      for( const T value : { T( 0 ), -T( 0 ), T( 1.5 ), T( 0.1 ), std::nextafter( T( 1 ), T( 2 ) ), limits::denorm_min(), limits::min(), limits::max(), limits::lowest() } ) {
         const parameter p( value );
         const auto* text = p.template value< 0 >();
         TEST_ASSERT( same_value( result::from( text ), value ) );
         if( !format ) {
            format = probe_to_chars( value );
         }
         if( !parse ) {
            parse = probe_from_chars( text, value );
         }
      }
      std::cout << name << " (" << limits::digits << " significand bits, max_exponent=" << limits::max_exponent
                << ") to_chars=" << ( format ? format : "passed" ) << " from_chars=" << ( parse ? parse : "passed" ) << '\n';

      TEST_ASSERT( std::string_view( parameter( T( 1.5 ) ).template value< 0 >() ) == "1.5" );
      TEST_ASSERT( std::string_view( parameter( -T( 0 ) ).template value< 0 >() ) == "-0" );
      TEST_ASSERT( std::string_view( parameter( limits::infinity() ).template value< 0 >() ) == "INF" );
      TEST_ASSERT( std::string_view( parameter( -limits::infinity() ).template value< 0 >() ) == "-INF" );
      TEST_ASSERT( std::string_view( parameter( limits::quiet_NaN() ).template value< 0 >() ) == "NAN" );
      TEST_ASSERT( result::from( "-1.25" ) == T( -1.25 ) );
      TEST_ASSERT( result::from( ".5" ) == T( 0.5 ) );
      TEST_ASSERT( result::from( "1." ) == T( 1 ) );
      TEST_ASSERT( same_value( result::from( "-0.0" ), -T( 0 ) ) );
      TEST_ASSERT( result::from( "1e+2" ) == T( 100 ) );
      TEST_ASSERT( result::from( "25E-1" ) == T( 2.5 ) );
      TEST_ASSERT( result::from( "iNf" ) == limits::infinity() );
      TEST_ASSERT( result::from( "-INF" ) == -limits::infinity() );
      TEST_ASSERT( result::from( "InFiNiTy" ) == limits::infinity() );
      TEST_ASSERT( result::from( "-Infinity" ) == -limits::infinity() );
      TEST_ASSERT( std::isnan( result::from( "NaN" ) ) );
      TEST_ASSERT( std::isnan( result::from( "-nAn" ) ) );

      const std::initializer_list< const char* > invalid = {
         "", "+", "-", " 1", "\t1", "1 ", "+ 1", "+0", "+1.25", "+.5", "+25E-1",
         // Special values must match the entire input.
         "+iNf",
         "+Infinity",
         "+NaN",
         "in",
         "-infi",
         "Infinityx",
         "inf ",
         "NaNx",
         "--NaN",
         // Native parsers disagree on which payloads are valid.
         "nan()",
         "NaN(123)",
         "-nan(payload)",
         "nan(a b)",
         "nan(1,2)",
         "nan(@)",
         // Invalid decimal syntax and range errors.
         "1,5",
         "1e",
         "1.5x",
         "+-1",
         "++1",
         "-+1",
         "0x1.8p+1",
         "+0X1",
         "-0x1p0",
         "1e10000",
         "1e-10000"
      };
      for( const auto* input : invalid ) {
         try {
            (void)result::from( input );
            TEST_FAILED;
         }
         catch( const tao::pq::conversion_error& ) {
            continue;
         }
      }
   }

   void check_at_exit()
   {
      if( tao::pq::result_traits< float >::from( "1.25" ) != 1.25F || tao::pq::result_traits< double >::from( "1.25" ) != 1.25 || tao::pq::result_traits< long double >::from( "1.25" ) != 1.25L ) {
         std::abort();
      }
   }

   void run()
   {
      // Register before the first conversion so this runs after destruction
      // of any function-local statics initialized by the parser.
      TEST_ASSERT( std::atexit( check_at_exit ) == 0 );
      check< float >( "float" );
      check< double >( "double" );
      check< long double >( "long double" );

      // Keep max_digits10 precision even when a shorter string would round trip.
      TEST_ASSERT( std::string_view( tao::pq::parameter_traits< double >( 0.1 ).value< 0 >() ) == "0.10000000000000001" );
      char buffer[ 4 ] = { 'x', 'x', 'x', 'x' };
      tao::pq::internal::format_floating_point( buffer, 1.5 );
      TEST_ASSERT( std::string_view( buffer, 3 ) == "1.5" );
      TEST_ASSERT( buffer[ 3 ] == '\0' );
      char too_small[ 3 ];
      TEST_THROWS( tao::pq::internal::format_floating_point( too_small, 1.5 ) );
      TEST_THROWS( tao::pq::internal::format_floating_point( too_small, std::numeric_limits< double >::infinity() ) );
      TEST_THROWS( tao::pq::internal::format_floating_point( {}, 1.5 ) );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
