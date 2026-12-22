// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_CHANNEL_NAME_HPP
#define TAO_PQ_INTERNAL_CHANNEL_NAME_HPP

#include <cstddef>
#include <stdexcept>
#include <string_view>

#include <tao/pq/text_type.hpp>

namespace tao::pq::internal
{
   // PostgreSQL's default identifier limit, measured before SQL quoting.
   inline constexpr std::size_t max_channel_length = 63;

   template< text_type T >
   [[nodiscard]] constexpr auto checked_channel_name( T& value ) -> std::string_view
   {
      const auto channel = checked_text_view( value );
      if( channel.empty() ) {
         throw std::invalid_argument( "empty notification channel" );
      }
      if( channel.size() > max_channel_length ) {
         throw std::invalid_argument( "notification channel exceeds 63 bytes" );
      }
      return channel;
   }

}  // namespace tao::pq::internal

#endif
