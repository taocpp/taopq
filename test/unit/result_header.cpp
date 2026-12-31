// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result.hpp>

#include <tao/pq/result_traits_array.hpp>
#include <tao/pq/result_traits_pair.hpp>

#include <concepts>
#include <list>
#include <map>
#include <optional>
#include <vector>

static_assert( requires( const tao::pq::result& value ) {
   { value.as_container< std::map< int, int > >() } -> std::same_as< std::map< int, int > >;
   { value.as_container< std::list< int > >() } -> std::same_as< std::list< int > >;
   value.iter< int >();
   { value.optional< int >() } -> std::same_as< std::optional< int > >;
   { value.as< std::vector< int > >() } -> std::same_as< std::vector< int > >;
} );

auto main() -> int
{
   return 0;
}
