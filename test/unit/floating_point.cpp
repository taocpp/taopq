// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/result_traits.hpp"
#include "utils/run.hpp"

#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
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
      return ( a == b ) && ( std::signbit( a ) == std::signbit( b ) );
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
         if( ( ec != std::errc() ) || ( ptr != end ) ) {
            return "failed";
         }
         return same_value( parsed, value ) ? nullptr : "inexact";
      }
      return "unavailable";
   }

   template< typename T >
   void check( const char* name )
   {
      using namespace tao::pq::test;
      static_assert( check_result< T, conversion::direct, lifetime::self_contained >() );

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

      TEST_ASSERT( result::from( "-1.25" ) == T( -1.25 ) );
      TEST_ASSERT( result::from( ".5" ) == T( 0.5 ) );
      TEST_ASSERT( result::from( "-.0625" ) == T( -0.0625 ) );
      TEST_ASSERT( result::from( "01" ) == T( 1 ) );
      TEST_ASSERT( result::from( "1." ) == T( 1 ) );
      TEST_ASSERT( same_value( result::from( "-00" ), -T( 0 ) ) );
      TEST_ASSERT( same_value( result::from( "-0." ), -T( 0 ) ) );
      TEST_ASSERT( same_value( result::from( "-0.0" ), -T( 0 ) ) );
      TEST_ASSERT( result::from( "3.1415927410125732421875" ) == T( 3.1415927410125732421875 ) );
      TEST_ASSERT( result::from( "0000000000000000000000000000000000000.0000000000000000000000000000000000000" ) == T( 0 ) );
      TEST_ASSERT( result::from( "0000000000000000000000000000000000001.0000000000000000000000000000000000000" ) == T( 1 ) );
      TEST_ASSERT( result::from( "1e+2" ) == T( 100 ) );
      TEST_ASSERT( result::from( "25E-1" ) == T( 2.5 ) );
      TEST_ASSERT( result::from( "iNf" ) == limits::infinity() );
      TEST_ASSERT( result::from( "-INF" ) == -limits::infinity() );
      TEST_ASSERT( result::from( "InFiNiTy" ) == limits::infinity() );
      TEST_ASSERT( result::from( "-Infinity" ) == -limits::infinity() );
      TEST_ASSERT( std::isnan( result::from( "NaN" ) ) );
      TEST_ASSERT( std::isnan( result::from( "-nAn" ) ) );

      const std::initializer_list< const char* > invalid = {
         "\t1", "+ 1", "+0", "+1.25", "+.5", "+25E-1",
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
         // Invalid decimal syntax.
         "1,5",
         "1e",
         "1.5x",
         "+-1",
         "++1",
         "-+1",
         "0x1.8p+1",
         "+0X1",
         "-0x1p0"
      };
      for( const auto* input : invalid ) {
         check_invalid_conversion< T >( input );
      }
   }

   struct decimal_comma final : std::numpunct< char >
   {
      [[nodiscard]] auto do_decimal_point() const -> char override
      {
         return ',';
      }

      [[nodiscard]] auto do_thousands_sep() const -> char override
      {
         return '.';
      }

      [[nodiscard]] auto do_grouping() const -> std::string override
      {
         return "\3";
      }
   };

   template< typename T >
   void check_conversions( const std::locale& expected )
   {
      const tao::pq::parameter_traits< T > parameter( T( 1234.5 ) );
      TEST_ASSERT( std::string_view( parameter.template value< 0 >() ) == "1234.5" );
      TEST_ASSERT( std::locale() == expected );
      TEST_ASSERT( tao::pq::result_traits< T >::from( "1234.5" ) == T( 1234.5 ) );
      TEST_ASSERT( std::locale() == expected );
      TEST_THROWS( tao::pq::result_traits< T >::from( "1.234,5" ) );
      TEST_ASSERT( std::locale() == expected );
   }

   void check_cpp_locale()
   {
      // An unnamed locale changes the defaults for new streams independently of LC_NUMERIC.
      const std::string numeric = std::setlocale( LC_NUMERIC, nullptr );
      const std::locale custom( std::locale::classic(), new decimal_comma );
      const auto previous = std::locale::global( custom );
      std::ostringstream stream;
      stream << 1234.5;
      TEST_ASSERT( stream.str() == "1.234,5" );
      TEST_ASSERT( numeric == std::setlocale( LC_NUMERIC, nullptr ) );
      check_conversions< float >( custom );
      check_conversions< double >( custom );
      check_conversions< long double >( custom );
      TEST_ASSERT( numeric == std::setlocale( LC_NUMERIC, nullptr ) );
      std::locale::global( previous );
   }

   void check_at_exit()
   {
      if( ( tao::pq::result_traits< float >::from( "1.25" ) != 1.25F ) || ( tao::pq::result_traits< double >::from( "1.25" ) != 1.25 ) || ( tao::pq::result_traits< long double >::from( "1.25" ) != 1.25L ) ) {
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
      check_cpp_locale();

      // These decimals round to nonzero values even when strtof sets ERANGE.
      using float_traits = tao::pq::result_traits< float >;
      TEST_ASSERT( float_traits::from( "1.17549435e-38" ) == std::numeric_limits< float >::min() );
      TEST_ASSERT( float_traits::from( "1e-45" ) == std::numeric_limits< float >::denorm_min() );
      TEST_ASSERT( float_traits::from( "-1e-45" ) == -std::numeric_limits< float >::denorm_min() );

      // Keep max_digits10 precision even when a shorter string would round trip.
      TEST_ASSERT( std::string_view( tao::pq::parameter_traits< double >( 0.1 ).value< 0 >() ) == "0.10000000000000001" );
      char buffer[ 4 ] = { 'x', 'x', 'x', 'x' };
      TEST_ASSERT( tao::pq::internal::format_floating_point( buffer, 1.5 ) == 3 );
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
