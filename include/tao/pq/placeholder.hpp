// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PLACEHOLDER_HPP
#define TAO_PQ_PLACEHOLDER_HPP

#include <cstddef>
#include <string>

namespace tao::pq
{
   [[nodiscard]] auto placeholder( std::size_t position ) -> std::string;

   [[nodiscard]] auto placeholders( std::size_t count, std::size_t first = 1 ) -> std::string;

}  // namespace tao::pq

#endif
