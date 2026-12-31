// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_COPY_READ_STATUS_HPP
#define TAO_PQ_COPY_READ_STATUS_HPP

#include <cstdint>
#include <string_view>

#include <tao/pq/internal/format_as.hpp>

namespace tao::pq
{
   enum class copy_read_status : std::uint8_t
   {
      pending,
      row,
      done
   };

   [[nodiscard]] constexpr auto taopq_format_as( const copy_read_status value ) noexcept -> std::string_view
   {
      switch( value ) {
         case copy_read_status::pending:
            return "pending";

         case copy_read_status::row:
            return "row";

         case copy_read_status::done:
            return "done";

         default:
            return "<unknown>";
      }
   }

}  // namespace tao::pq

#endif
