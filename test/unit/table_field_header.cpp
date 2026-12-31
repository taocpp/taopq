// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_field.hpp>

#include <concepts>

static_assert( requires( const tao::pq::table_field& field ) {
   { field == tao::pq::null } -> std::same_as< bool >;
   { tao::pq::null == field } -> std::same_as< bool >;
   { field != tao::pq::null } -> std::same_as< bool >;
   { tao::pq::null != field } -> std::same_as< bool >;
} );

auto main() -> int
{
   // Keep both specializations in optimized builds to check their definitions at link time.
   const volatile auto as = &tao::pq::table_field::as< int >;
   const volatile auto optional = &tao::pq::table_field::optional< int >;
   return ( as == nullptr ) || ( optional == nullptr );
}
