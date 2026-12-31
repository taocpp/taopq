// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_ERROR_CONTEXT_VISIBILITY_HPP
#define TAO_PQ_ERROR_CONTEXT_VISIBILITY_HPP

#include <cstdint>
#include <string_view>

#include <libpq-fe.h>

#include <tao/pq/internal/format_as.hpp>

namespace tao::pq
{
   enum class error_context_visibility : std::uint8_t
   {
      never = PQSHOW_CONTEXT_NEVER,
      errors = PQSHOW_CONTEXT_ERRORS,
      always = PQSHOW_CONTEXT_ALWAYS
   };

   [[nodiscard]] constexpr auto taopq_format_as( const error_context_visibility value ) noexcept -> std::string_view
   {
      switch( value ) {
         case error_context_visibility::never:
            return "never";

         case error_context_visibility::errors:
            return "errors";

         case error_context_visibility::always:
            return "always";

         default:
            return "<unknown>";
      }
   }

}  // namespace tao::pq

#endif
