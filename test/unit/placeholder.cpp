// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/placeholder.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   template< typename T >
   concept single = requires( parameter<>& p, T&& value ) {
      { p.bind_placeholder( std::forward< T >( value ) ) } -> std::same_as< std::string >;
   };

   static_assert( single< int > );
   static_assert( single< decltype( "abc" ) > );
   static_assert( single< std::optional< int > > );
   static_assert( !single< std::pair< int, int > > );
   static_assert( !single< std::tuple< int, int > > );
   static_assert( !single< std::optional< std::pair< int, int > > > );
   static_assert( !single< parameter< 1 > > );
   static_assert( noexcept( std::declval< parameter<>& >().bind_placeholders() ) );
   static_assert( !noexcept( std::declval< parameter<>& >().bind_placeholders( parameter<>{} ) ) );

   template< typename Exception >
   void reject( const auto& operation, const std::string_view detail = {} )
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( std::string_view( e.what() ).contains( detail ) );
      }
   }

   template< typename T >
   concept positional_range = requires( T n ) { placeholders( n, n ); };

   static_assert( !positional_range< std::size_t > );

   void check_ranges()
   {
      constexpr std::size_t limit = PQ_QUERY_PARAM_MAX_LIMIT;
      constexpr auto largest = std::numeric_limits< std::size_t >::max();
      TEST_ASSERT( placeholder( 1 ) == "$1" );
      TEST_ASSERT( placeholder( limit ) == "$65535" );
      TEST_ASSERT( placeholders( 0 ).empty() );
      TEST_ASSERT( placeholders( placeholder_range{} ).empty() );
      TEST_ASSERT( placeholders( { .count = 3 } ) == placeholders( 3 ) );
      TEST_ASSERT( placeholders( { .first = 4, .count = 2 } ) == "$4, $5" );
      TEST_ASSERT( placeholders( { .first = limit, .count = 0 } ).empty() );
      TEST_ASSERT( placeholders( 3 ) == "$1, $2, $3" );
      TEST_ASSERT( placeholders( { .first = 9, .count = 3 } ) == "$9, $10, $11" );
      TEST_ASSERT( placeholders( { .first = 99, .count = 2 } ) == "$99, $100" );
      TEST_ASSERT( placeholders( { .first = limit - 1, .count = 2 } ) == "$65534, $65535" );
      const auto all = placeholders( limit );
      TEST_ASSERT( all.starts_with( "$1, $2, " ) && all.ends_with( ", $65535" ) );
      TEST_ASSERT( std::ranges::count( all, '$' ) == PQ_QUERY_PARAM_MAX_LIMIT );
      reject< std::invalid_argument >( [] { return placeholder( 0 ); } );
      reject< std::invalid_argument >( [] { return placeholders( { .first = 0, .count = 0 } ); } );
      reject< std::length_error >( [] { return placeholder( limit + 1 ); } );
      reject< std::length_error >( [] { return placeholders( limit + 1 ); } );
      reject< std::length_error >( [] { return placeholders( { .first = limit, .count = 2 } ); }, "limit 65535 (first: 65535, count: 2)" );
      reject< std::length_error >( [] { return placeholders( { .first = 2, .count = largest } ); } );
      reject< std::length_error >( [] { return placeholders( { .first = largest, .count = 0 } ); } );
   }

   void check_bindings()
   {
      parameter< 10 > p;
      const parameter<> empty;
      TEST_ASSERT( p.placeholders().empty() );
      TEST_ASSERT( p.bind_placeholders().empty() );
      TEST_ASSERT( p.bind_placeholders( empty ).empty() );
      p.bind( 1 );
      TEST_ASSERT( p.bind_placeholders( empty, empty ).empty() );
      const auto scalar = p.bind_placeholder( null );
      TEST_ASSERT( scalar == "$2" );
      const auto group = p.bind_placeholders( std::pair( 3, 4 ), empty, std::tuple( 5, 6 ), std::optional< int >(), std::optional< int >( 8 ) );
      TEST_ASSERT( group == "$3, $4, $5, $6, $7, $8" );
      TEST_ASSERT( p.bind_placeholders( parameter<>( 9 ), 10 ) == "$9, $10" );
      TEST_ASSERT( p.bind_placeholders( empty ).empty() );
      TEST_ASSERT( p.placeholders() == placeholders( 10 ) );
      reject< std::length_error >( [ & ] { return p.bind_placeholder( 11 ); } );
      TEST_ASSERT( p.size() == 10 );
      p.reset( 1, 2 );
      TEST_ASSERT( p.bind_placeholders( p, p ) == "$3, $4, $5, $6" );
      reject< std::length_error >( [ & ] { return p.bind_placeholders( p ); } );
      TEST_ASSERT( p.size() == 6 );
      p.reset();
      TEST_ASSERT( p.bind_placeholder( "new" ) == "$1" );
      TEST_ASSERT( ( scalar == "$2" ) && ( group == "$3, $4, $5, $6, $7, $8" ) );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( [] {
      check_ranges();
      check_bindings();
   } );
}
