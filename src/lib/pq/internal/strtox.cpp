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
#include <string>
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
#include <tao/pq/internal/strtox.hpp>

namespace tao::pq::internal
{
   namespace
   {
      template< typename >
      inline constexpr const char* message = nullptr;

      // clang-format off
      template<> inline constexpr auto message< float > = "tao::pq::internal::strtof() failed for input: ";
      template<> inline constexpr auto message< double > = "tao::pq::internal::strtod() failed for input: ";
      template<> inline constexpr auto message< long double > = "tao::pq::internal::strtold() failed for input: ";
      // clang-format on

      template< typename T >
      [[nodiscard]] auto failure_message( const char* input ) -> std::string
      {
         return std::string( message< T > ) + input;
      }

#ifndef _WIN32
      template< typename T >
      [[nodiscard]] auto parse_with_c_locale( const char* input, T& value ) -> bool
      {
         // Older libc++ lacks floating-point from_chars. Use a private locale
         // without changing the application's process or thread locale.
         constexpr auto release = []( locale_t loc ) { freelocale( loc ); };
         static const std::unique_ptr< std::remove_pointer_t< locale_t >, decltype( release ) > locale( newlocale( LC_ALL_MASK, "C", nullptr ), release );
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
         const bool rounded = errno == ERANGE && value != 0 && std::abs( value ) <= std::numeric_limits< T >::min();
         return ( errno == 0 || rounded ) && end != input && *end == '\0';
      }
#endif

      template< typename T >
      [[nodiscard]] auto parse_number( const std::string_view text, T& value ) -> bool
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
            const auto [ ptr, ec ] = std::from_chars( first, last, value, std::chars_format::general );
            return ec == std::errc() && ptr == last;
         }
      }

      [[nodiscard]] auto matches_keyword( const std::string_view text, const std::string_view lowercase ) -> bool
      {
         // Match ASCII letters independently of the application's locale.
         return std::ranges::equal( text, lowercase, []( const char c, const char lower ) {
            return c == lower || c == lower - 'a' + 'A';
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
            throw conversion_error( failure_message< T >( input ) );
         }
         // The C fallback also accepts hexadecimal input.
         if( magnitude.starts_with( "0x" ) || magnitude.starts_with( "0X" ) ) {
            throw conversion_error( failure_message< T >( input ) );
         }
#if LDBL_MANT_DIG == DBL_MANT_DIG && LDBL_MAX_EXP == DBL_MAX_EXP && LDBL_MIN_EXP == DBL_MIN_EXP
         // Some libraries only provide the double overload on these targets.
         using parse_type = std::conditional_t< std::same_as< T, long double >, double, T >;
#else
         using parse_type = T;
#endif
         parse_type value;
         if( !parse_number( text, value ) ) {
            throw conversion_error( failure_message< T >( input ) );
         }
         return value;
      }

   }  // namespace

   [[nodiscard]] auto strtof( const char* input ) -> float
   {
      return str_to_floating_point< float >( input );
   }

   [[nodiscard]] auto strtod( const char* input ) -> double
   {
      return str_to_floating_point< double >( input );
   }

   [[nodiscard]] auto strtold( const char* input ) -> long double
   {
      return str_to_floating_point< long double >( input );
   }

}  // namespace tao::pq::internal
