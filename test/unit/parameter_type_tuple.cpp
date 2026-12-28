// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "parameter_type.hpp"

#include <cstddef>
#include <tuple>
#include <utility>

namespace
{
   using namespace tao::pq::test;

   template< std::size_t... Is >
   consteval auto check_wide_tuple( std::index_sequence< Is... > ) -> bool
   {
      using tuple = std::tuple< decltype( Is )... >;
      return check_argument< tuple&, all_calls, sizeof...( Is ) >() && check_argument< tuple, all_calls, sizeof...( Is ) >();
   }

   static_assert( check_wide_tuple( wide_indices{} ) );
}  // namespace
