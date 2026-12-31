// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CONVERSION_DIAGNOSTICS_HPP
#define TAO_PQ_CONVERSION_DIAGNOSTICS_HPP

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace tao::pq
{
   struct conversion_diagnostics
   {
      // Zero-based positions in the current result and the full, unsliced row.
      std::optional< std::size_t > row = std::nullopt;
      std::optional< std::size_t > column = std::nullopt;
      std::optional< std::string > column_name = std::nullopt;

      // Zero-based input positions, outermost dimension first.
      std::vector< std::size_t > array_indices{};
   };

}  // namespace tao::pq

#endif
