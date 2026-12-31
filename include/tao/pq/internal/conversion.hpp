// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_CONVERSION_HPP
#define TAO_PQ_INTERNAL_CONVERSION_HPP

#include <source_location>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <tao/pq/conversion_diagnostics.hpp>

namespace tao::pq::internal
{
   // Only built-in parsers throw this. User conversions can throw conversion_error
   // themselves and must pass through field and array conversions unchanged.
   struct conversion_failure
   {
      std::string message;
      std::source_location location;
      conversion_diagnostics diagnostics;

      // MSVC 19.44 and 19.52 report line zero for current() in a default
      // member initializer with parenthesized aggregate initialization.
      explicit conversion_failure( std::string text, conversion_diagnostics details = {}, const std::source_location origin = std::source_location::current() )
         : message( std::move( text ) ),
           location( origin ),
           diagnostics( std::move( details ) )
      {}

      [[noreturn]] void raise();
   };

   [[nodiscard]] auto value_message( std::string_view target, std::string_view reason, std::string_view input ) -> std::string;
   [[nodiscard]] auto number_message( std::string_view target, std::string_view input, std::errc error ) -> std::string;

}  // namespace tao::pq::internal

#endif
