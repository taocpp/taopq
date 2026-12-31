// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_STATEMENT_TYPE_HPP
#define TAO_PQ_STATEMENT_TYPE_HPP

#include <concepts>
#include <type_traits>

#include <tao/pq/prepared.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   // Execution treats text as SQL. Description and deallocation accept the same
   // argument types but interpret text as a prepared statement name.
   // clang-format off
   template< typename T >
   concept statement_type = text_type< T > ||
                            std::same_as< std::remove_reference_t< T >, prepared > ||
                            std::same_as< std::remove_reference_t< T >, const prepared > ||
                            std::same_as< std::remove_reference_t< T >, prepared_literal > ||
                            std::same_as< std::remove_reference_t< T >, const prepared_literal >;
   // clang-format on

}  // namespace tao::pq

#endif
