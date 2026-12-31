// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_INTEGER_TYPE_HPP
#define TAO_PQ_INTERNAL_INTEGER_TYPE_HPP

#include <concepts>

namespace tao::pq::internal
{
   // clang-format off
   template< typename T >
   concept integer_type = std::same_as< T, signed char > || std::same_as< T, unsigned char > ||
                          std::same_as< T, short > || std::same_as< T, unsigned short > ||
                          std::same_as< T, int > || std::same_as< T, unsigned int > ||
                          std::same_as< T, long > || std::same_as< T, unsigned long > ||
                          std::same_as< T, long long > || std::same_as< T, unsigned long long >;
   // clang-format on

}  // namespace tao::pq::internal

#endif
