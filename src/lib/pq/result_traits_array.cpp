// Copyright (c) 2024-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits_array.hpp>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <system_error>

#include <tao/pq/internal/conversion.hpp>

namespace tao::pq::internal
{
   auto parse_array_extent( const char*& value ) -> std::size_t
   {
      if( *value != '[' ) {
         throw conversion_failure( "expected '[' at start of array dimension" );
      }
      const auto* end = std::strchr( ++value, ']' );
      if( !end ) {
         throw conversion_failure( "unterminated array dimension" );
      }
      std::int32_t lower;
      const auto [ colon, lower_error ] = std::from_chars( value, end, lower );
      if( ( lower_error != std::errc() ) || ( colon == end ) || ( *colon != ':' ) ) {
         throw conversion_failure( "invalid array lower bound" );
      }
      std::int32_t upper;
      const auto [ ptr, upper_error ] = std::from_chars( colon + 1, end, upper );
      if( ( upper_error != std::errc() ) || ( ptr != end ) ) {
         throw conversion_failure( "invalid array upper bound" );
      }
      const auto extent = static_cast< std::int64_t >( upper ) - lower + 1;
      if( ( extent <= 0 ) || ( extent > std::numeric_limits< std::int32_t >::max() ) ) {
         throw conversion_failure( "invalid array dimension length" );
      }
      value = end + 1;
      return static_cast< std::size_t >( extent );
   }

   auto parse_array_element( const char*& value, const char delimiter ) -> array_element
   {
      const bool quoted = ( *value == '"' );
      if( quoted ) {
         ++value;
      }
      const char unquoted_special[] = { delimiter, '{', '}', '"', '\\', '\0' };
      array_element result{ {}, quoted };
      while( const auto* pos = std::strpbrk( value, quoted ? "\\\"" : unquoted_special ) ) {
         result.text.append( value, pos );
         if( *pos == '\\' ) {
            if( pos[ 1 ] == '\0' ) {
               throw conversion_failure( "unterminated array escape sequence" );
            }
            result.quoted_or_escaped = true;
            result.text += pos[ 1 ];
            value = pos + 2;
            continue;
         }
         if( quoted ) {
            value = pos + 1;
         }
         else {
            if( ( *pos == '{' ) || ( *pos == '"' ) ) {
               throw conversion_failure( "unexpected brace or quote in array element" );
            }
            value = pos;
         }
         return result;
      }
      throw conversion_failure( quoted ? "unterminated quoted array element" : "unterminated array element" );
   }

}  // namespace tao::pq::internal
