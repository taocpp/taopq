// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits_array.hpp>

#include <cstring>
#include <stdexcept>
#include <string>

namespace tao::pq::internal
{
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
