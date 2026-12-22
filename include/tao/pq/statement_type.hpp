// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_STATEMENT_TYPE_HPP
#define TAO_PQ_STATEMENT_TYPE_HPP

#include <concepts>
#include <string>
#include <type_traits>

#include <tao/pq/prepared.hpp>

namespace tao::pq
{
   // Only the type check decays arrays. Validation uses the original bound and constness.
   // clang-format off
   template< typename T >
   concept statement_type = !std::is_volatile_v< std::remove_reference_t< T > > &&
                            !std::is_unbounded_array_v< std::remove_reference_t< T > > &&
                            ( std::same_as< std::decay_t< T >, prepared > ||
                              std::same_as< std::decay_t< T >, std::string > ||
                              std::same_as< std::decay_t< T >, const char* > ||
                              std::same_as< std::decay_t< T >, char* > );
   // clang-format on

}  // namespace tao::pq

#endif
