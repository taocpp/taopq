// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits_array.hpp>

#include <tao/pq/table_reader.hpp>

#include <concepts>
#include <functional>
#include <map>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

static_assert( requires( tao::pq::table_reader& reader ) {
   reader.iter< int >();
   { reader.row().optional< int >() } -> std::same_as< std::optional< int > >;
   { reader.row().as< std::vector< int > >() } -> std::same_as< std::vector< int > >;
   { reader.vector< std::pair< int, int > >() } -> std::same_as< std::vector< std::pair< int, int > > >;
   { reader.map< int, int, std::greater< int > >() } -> std::same_as< std::map< int, int, std::greater< int > > >;
   { reader.as_container< std::unordered_set< int > >() } -> std::same_as< std::unordered_set< int > >;
} );

auto main() -> int
{
   return 0;
}
