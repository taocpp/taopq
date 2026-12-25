// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result.hpp>

#include <tao/pq/result_traits_array.hpp>

#include <concepts>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

static_assert( requires( const tao::pq::result& value ) {
   { value.vector< int, std::allocator< int > >() } -> std::same_as< std::vector< int > >;
   { value.map< int, int, std::greater< int > >() } -> std::same_as< std::map< int, int, std::greater< int > > >;
   { value.as_container< std::list< int > >() } -> std::same_as< std::list< int > >;
   { value.optional< int >() } -> std::same_as< std::optional< int > >;
   { value.pair< int, int >() } -> std::same_as< std::pair< int, int > >;
   { value.tuple< int, int >() } -> std::same_as< std::tuple< int, int > >;
   { value.as< std::vector< int > >() } -> std::same_as< std::vector< int > >;
} );

auto main() -> int
{
   return 0;
}
