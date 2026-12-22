// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits_array.hpp>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace tao::pq::internal
{
   auto parse_array_extent( const char*& value ) -> std::size_t
   {
      if( *value != '[' ) {
         throw std::invalid_argument( "expected '[' at start of array dimension" );
      }
      const auto* end = std::strchr( ++value, ']' );
      if( !end ) {
         throw std::invalid_argument( "unterminated array dimension" );
      }
      std::int32_t lower;
      const auto [ colon, lower_error ] = std::from_chars( value, end, lower );
      if( lower_error != std::errc() || colon == end || *colon != ':' ) {
         throw std::invalid_argument( "invalid array lower bound" );
      }
      std::int32_t upper;
      const auto [ ptr, upper_error ] = std::from_chars( colon + 1, end, upper );
      if( upper_error != std::errc() || ptr != end ) {
         throw std::invalid_argument( "invalid array upper bound" );
      }
      const auto extent = static_cast< std::int64_t >( upper ) - lower + 1;
      if( extent <= 0 || extent > std::numeric_limits< std::int32_t >::max() ) {
         throw std::invalid_argument( "invalid array dimension length" );
      }
      value = end + 1;
      return static_cast< std::size_t >( extent );
   }

   auto parse_array_element( const char*& value, const char delimiter ) -> array_element
   {
      const bool quoted = *value == '"';
      if( quoted ) {
         ++value;
      }
      const char unquoted_special[] = { delimiter, '{', '}', '"', '\\', '\0' };
      array_element result{ {}, quoted };
      while( const auto* pos = std::strpbrk( value, quoted ? "\\\"" : unquoted_special ) ) {
         result.text.append( value, pos );
         if( *pos == '\\' ) {
            if( pos[ 1 ] == '\0' ) {
               throw std::invalid_argument( "unterminated array escape sequence" );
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
            if( *pos == '{' || *pos == '"' ) {
               throw std::invalid_argument( "unexpected brace or quote in array element" );
            }
            value = pos;
         }
         return result;
      }
      throw std::invalid_argument( quoted ? "unterminated quoted array element" : "unterminated array element" );
   }

}  // namespace tao::pq::internal
