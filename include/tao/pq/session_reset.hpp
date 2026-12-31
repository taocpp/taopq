// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_SESSION_RESET_HPP
#define TAO_PQ_SESSION_RESET_HPP

#include <cstdint>
#include <string_view>

#include <tao/pq/internal/format_as.hpp>

namespace tao::pq
{
   enum class session_reset : std::uint8_t
   {
      preserve,
      discard_all
   };

   [[nodiscard]] constexpr auto taopq_format_as( const session_reset value ) noexcept -> std::string_view
   {
      switch( value ) {
         case session_reset::preserve:
            return "preserve";

         case session_reset::discard_all:
            return "discard_all";

         default:
            return "<unknown>";
      }
   }

}  // namespace tao::pq

#endif
