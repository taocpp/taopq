// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstdlib>
#include <limits>
#include <string_view>
#include <system_error>
#include <type_traits>

#ifndef _WIN32
#include <locale.h>
#include <memory>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#endif

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/conversion.hpp>
#include <tao/pq/internal/demangle.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq::internal
{
   namespace
   {
#ifndef _WIN32
      template< typename T >
      [[nodiscard]] auto parse_with_c_locale( const char* input, T& value ) -> std::from_chars_result
      {
         // Keep the locale local to the call so parsing also works during static destruction.
         constexpr auto release = []( locale_t loc ) { freelocale( loc ); };
         const std::unique_ptr< std::remove_pointer_t< locale_t >, decltype( release ) > locale( newlocale( LC_ALL_MASK, "C", nullptr ), release );
         if( !locale ) {
            throw error( "unable to create C locale for floating-point conversion" );
         }
         char* end;
         errno = 0;
         if constexpr( std::same_as< T, float > ) {
            value = strtof_l( input, &end, locale.get() );
         }
         else if constexpr( std::same_as< T, double > ) {
            value = strtod_l( input, &end, locale.get() );
         }
         else {
            value = strtold_l( input, &end, locale.get() );
         }
         // Underflow can round to a subnormal or even the smallest normal value.
         const bool rounded = ( errno == ERANGE ) && ( value != 0 ) && ( std::abs( value ) <= std::numeric_limits< T >::min() );
         if( ( end == input ) || ( ( errno != 0 ) && ( errno != ERANGE ) ) ) {
            return { end, std::errc::invalid_argument };
         }
         return { end, ( ( errno == ERANGE ) && !rounded ) ? std::errc::result_out_of_range : std::errc() };
      }
#endif

      template< typename T >
      [[nodiscard]] auto parse_number( const std::string_view text, T& value ) -> std::from_chars_result
      {
         const auto* const first = text.data();
         const auto* const last = first + text.size();
#ifndef _WIN32
         if constexpr( !requires { std::from_chars( first, last, value, std::chars_format::general ); } ) {
            return parse_with_c_locale( first, value );
         }
         else
#endif
         {
            return std::from_chars( first, last, value, std::chars_format::general );
         }
      }

      [[nodiscard]] auto matches_keyword( const std::string_view text, const std::string_view lowercase ) -> bool
      {
         // Match ASCII letters independently of the application's locale.
         return std::ranges::equal( text, lowercase, []( const char c, const char lower ) {
            return ( c == lower ) || ( c == ( lower - 'a' + 'A' ) );
         } );
      }

      template< typename T >
      [[nodiscard]] auto str_to_floating_point( const char* input ) -> T
      {
         assert( input );
         const std::string_view text( input );
         const bool negative = text.starts_with( '-' );
         const auto magnitude = text.substr( negative ? 1 : 0 );
         // The native and fallback parsers accept different NaN payloads.
         if( magnitude.empty() || !std::string_view( "0123456789." ).contains( magnitude.front() ) ) {
            if( matches_keyword( magnitude, "nan" ) ) {
               return negative ? -std::numeric_limits< T >::quiet_NaN() : std::numeric_limits< T >::quiet_NaN();
            }
            if( matches_keyword( magnitude, "inf" ) || matches_keyword( magnitude, "infinity" ) ) {
               return negative ? -std::numeric_limits< T >::infinity() : std::numeric_limits< T >::infinity();
            }
            throw conversion_failure( number_message( demangle< T >(), text, std::errc::invalid_argument ) );
         }
         // The C fallback also accepts hexadecimal input.
         if( magnitude.starts_with( "0x" ) || magnitude.starts_with( "0X" ) ) {
            throw conversion_failure( value_message( demangle< T >(), "unexpected hexadecimal prefix", text ) );
         }
#if ( LDBL_MANT_DIG == DBL_MANT_DIG ) && ( LDBL_MAX_EXP == DBL_MAX_EXP ) && ( LDBL_MIN_EXP == DBL_MIN_EXP )
         // Some libraries only provide the double overload on these targets.
         using parse_type = std::conditional_t< std::same_as< T, long double >, double, T >;
#else
         using parse_type = T;
#endif
         parse_type value;
         const auto [ ptr, ec ] = parse_number( text, value );
         if( ( ec != std::errc() ) || ( ptr != ( text.data() + text.size() ) ) ) {
            throw conversion_failure( number_message( demangle< T >(), text, ec ) );
         }
         return value;
      }

   }  // namespace

}  // namespace tao::pq::internal

namespace tao::pq
{
   auto result_traits< float >::parse( const char* value ) -> float
   {
      return internal::str_to_floating_point< float >( value );
   }

   auto result_traits< double >::parse( const char* value ) -> double
   {
      return internal::str_to_floating_point< double >( value );
   }

   auto result_traits< long double >::parse( const char* value ) -> long double
   {
      return internal::str_to_floating_point< long double >( value );
   }

}  // namespace tao::pq
