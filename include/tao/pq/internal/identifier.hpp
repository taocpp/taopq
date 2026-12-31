// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_IDENTIFIER_HPP
#define TAO_PQ_INTERNAL_IDENTIFIER_HPP

#include <cstddef>
#include <stdexcept>
#include <string_view>

#include <tao/pq/text_type.hpp>

namespace tao::pq::internal
{
   // PostgreSQL's default identifier limit, measured before SQL quoting.
   inline constexpr std::size_t max_identifier_length = 63;

   template< text_type T >
   [[nodiscard]] constexpr auto checked_identifier( T& value ) -> std::string_view
   {
      const auto identifier = checked_text_view( value );
      if( identifier.empty() ) {
         throw std::invalid_argument( "empty identifier" );
      }
      if( identifier.size() > max_identifier_length ) {
         throw std::invalid_argument( "identifier exceeds 63 bytes" );
      }
      return identifier;
   }

}  // namespace tao::pq::internal

#endif
