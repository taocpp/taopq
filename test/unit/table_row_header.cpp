// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_row.hpp>

#include <concepts>
#include <optional>
#include <tuple>
#include <utility>

static_assert( requires( const tao::pq::table_row& value ) {
   { value[ 0 ] } noexcept -> std::same_as< tao::pq::table_field >;
   { value[ 0 ].as< int >() } -> std::same_as< int >;
   { value.at( 0 ).optional< int >() } -> std::same_as< std::optional< int > >;
   { value.optional< int >() } -> std::same_as< std::optional< int > >;
   { value.pair< int, int >() } -> std::same_as< std::pair< int, int > >;
   { value.tuple< int, int >() } -> std::same_as< std::tuple< int, int > >;
   { value.optional< int >( 0 ) } -> std::same_as< std::optional< int > >;
} );

auto main() -> int
{
   return 0;
}
