// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_COPY_PARSER_HPP
#define TAO_PQ_INTERNAL_COPY_PARSER_HPP

#include <span>

namespace tao::pq::internal
{
   // Decode one complete default text COPY row in place. Discard both spans' contents on failure.
   void parse_copy_row( std::span< char > buffer, std::span< const char* > fields );

}  // namespace tao::pq::internal

#endif
