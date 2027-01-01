// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PLACEHOLDER_HPP
#define TAO_PQ_PLACEHOLDER_HPP

#include <cstddef>
#include <string>

namespace tao::pq
{
   struct placeholder_range
   {
      std::size_t first = 1;
      std::size_t count = 0;
   };

   [[nodiscard]] auto placeholder( std::size_t position ) -> std::string;

   [[nodiscard]] auto placeholders( std::size_t count ) -> std::string;
   [[nodiscard]] auto placeholders( placeholder_range range ) -> std::string;

   namespace internal
   {
      [[nodiscard]] auto row_placeholders( placeholder_range range, std::size_t columns ) -> std::string;
   }

}  // namespace tao::pq

#endif
