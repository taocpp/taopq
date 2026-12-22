// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits_array.hpp>

#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace tao::pq::internal
{
   auto parse_quoted( const char*& value ) -> std::string
   {
      std::string result;
      while( const auto* pos = std::strpbrk( value, "\\\"" ) ) {
         switch( *pos ) {
            case '\\':
               result.append( value, pos++ );
               result += *pos++;
               value = pos;
               break;

            case '"':
               result.append( value, pos++ );
               value = pos;
               return result;

            default:
               std::unreachable();
         }
      }
      throw std::invalid_argument( "unterminated quoted string" );
   }

   auto parse_unquoted( const char*& value, const char delimiter ) -> std::string
   {
      const char special[] = { delimiter, '}', '\0' };
      if( const auto* end = std::strpbrk( value, special ) ) {
         std::string result( value, end );
         value = end;
         return result;
      }
      throw std::invalid_argument( "unterminated unquoted string" );
   }

}  // namespace tao::pq::internal
