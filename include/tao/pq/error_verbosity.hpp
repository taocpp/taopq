// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_ERROR_VERBOSITY_HPP
#define TAO_PQ_ERROR_VERBOSITY_HPP

#include <cstdint>
#include <string_view>

#include <libpq-fe.h>

#include <tao/pq/internal/format_as.hpp>

namespace tao::pq
{
   enum class error_verbosity : std::uint8_t
   {
      terse = PQERRORS_TERSE,
      default_verbosity = PQERRORS_DEFAULT,
      verbose = PQERRORS_VERBOSE,
      sqlstate = PQERRORS_SQLSTATE
   };

   [[nodiscard]] constexpr auto taopq_format_as( const error_verbosity value ) noexcept -> std::string_view
   {
      switch( value ) {
         case error_verbosity::terse:
            return "terse";

         case error_verbosity::default_verbosity:
            return "default_verbosity";

         case error_verbosity::verbose:
            return "verbose";

         case error_verbosity::sqlstate:
            return "sqlstate";

         default:
            return "<unknown>";
      }
   }

}  // namespace tao::pq

#endif
