// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <array>
#include <concepts>
#include <list>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <tao/pq.hpp>
#include <tao/pq/internal/exclusive_scan.hpp>

using tao::pq::internal::exclusive_scan_t;

static_assert( std::same_as< exclusive_scan_t< std::index_sequence<> >, std::index_sequence<> > );
static_assert( std::same_as< exclusive_scan_t< std::index_sequence< 3 > >, std::index_sequence< 0 > > );
static_assert( std::same_as< exclusive_scan_t< std::index_sequence< 0, 2, 0, 1, 3, 0 > >, std::index_sequence< 0, 0, 2, 2, 3, 6 > > );
static_assert( std::same_as< exclusive_scan_t< std::integer_sequence< int, 3, -1, 2 > >, std::integer_sequence< int, 0, 3, 2 > > );

static_assert( !tao::pq::result_type< void > );

static_assert( tao::pq::result_type< bool > );

static_assert( tao::pq::result_type< char > );
static_assert( tao::pq::result_type< signed char > );
static_assert( tao::pq::result_type< unsigned char > );
static_assert( !tao::pq::result_type< wchar_t > );
static_assert( !tao::pq::result_type< char8_t > );
static_assert( !tao::pq::result_type< char16_t > );
static_assert( !tao::pq::result_type< char32_t > );

static_assert( tao::pq::result_type< short > );
static_assert( tao::pq::result_type< unsigned short > );
static_assert( tao::pq::result_type< int > );
static_assert( tao::pq::result_type< unsigned > );
static_assert( tao::pq::result_type< long > );
static_assert( tao::pq::result_type< unsigned long > );
static_assert( tao::pq::result_type< long long > );
static_assert( tao::pq::result_type< unsigned long long > );

static_assert( tao::pq::result_type< float > );
static_assert( tao::pq::result_type< double > );
static_assert( tao::pq::result_type< long double > );

static_assert( tao::pq::result_type< const char* > );
static_assert( tao::pq::result_type< std::string > );
static_assert( tao::pq::result_type< std::string_view > );

static_assert( tao::pq::result_type< tao::pq::binary > );
static_assert( !tao::pq::result_type< tao::pq::binary_view > );

static_assert( !tao::pq::result_type< std::span< std::byte > > );
static_assert( !tao::pq::result_type< std::span< std::byte, 42 > > );
static_assert( !tao::pq::result_type< std::span< const std::byte > > );
static_assert( !tao::pq::result_type< std::span< const std::byte, 42 > > );
static_assert( tao::pq::result_type< std::vector< std::byte > > );

// optional
static_assert( tao::pq::result_type< std::optional< int > > );
static_assert( tao::pq::result_type< std::optional< std::string > > );

// pair
static_assert( tao::pq::result_type< std::pair< bool, int > > );
static_assert( tao::pq::result_type< std::pair< std::string, tao::pq::binary > > );

// tuple
template< typename T >
concept nullable_result = requires { tao::pq::result_traits< T >::null(); };

static_assert( nullable_result< std::tuple< std::optional< int > > > );
static_assert( !nullable_result< std::tuple< int > > );
static_assert( !tao::pq::result_type< std::tuple<> > );
static_assert( tao::pq::result_type< std::tuple< int > > );
static_assert( tao::pq::result_type< std::tuple< bool, int, float > > );
static_assert( tao::pq::result_type< std::tuple< std::string, tao::pq::binary, unsigned > > );

// array
static_assert( !tao::pq::result_type< std::array< int, 42 > > );
static_assert( !tao::pq::result_type< std::array< std::string, 42 > > );
static_assert( tao::pq::result_type< std::list< std::string_view > > );
static_assert( tao::pq::result_type< std::set< double > > );
static_assert( tao::pq::result_type< std::unordered_set< char > > );
static_assert( !tao::pq::result_type< std::set< std::pair< int, double > > > );
static_assert( !tao::pq::result_type< std::set< std::tuple<> > > );
static_assert( tao::pq::result_type< std::set< std::tuple< int > > > );
static_assert( !tao::pq::result_type< std::set< std::tuple< bool, int, double > > > );

// note: vector<T> except for T == std::byte are registered as arrays by default
static_assert( tao::pq::result_type< std::vector< bool > > );
static_assert( tao::pq::result_type< std::vector< unsigned long long > > );

static_assert( tao::pq::result_type< std::vector< std::set< double > > > );
static_assert( tao::pq::result_type< std::set< std::vector< double > > > );

// aggregate
namespace example
{
   struct user
   {
      std::string name;
      int age;
      std::string planet;
   };

   struct user2
   {
      std::string name;
      int age;
      std::string planet;
   };

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

static_assert( tao::pq::result_type< example::user > );
static_assert( !tao::pq::result_type< example::user2 > );  // not registered

auto main() -> int
{
   // Use heap-backed strings so a copy cannot reuse the original buffer.
   {
      std::string input( 4096, 'a' );
      const auto* data = input.data();
      const auto result = tao::pq::internal::convert_array_element< std::string >( std::move( input ), false );
      TEST_ASSERT( result.data() == data );
      TEST_ASSERT( result == std::string( 4096, 'a' ) );
   }
   {
      std::string input( 4096, 'b' );
      const auto* data = input.data();
      const auto result = tao::pq::internal::convert_array_element< std::optional< std::string > >( std::move( input ), true );
      TEST_ASSERT( result.has_value() );
      TEST_ASSERT( result->data() == data );
      TEST_ASSERT( *result == std::string( 4096, 'b' ) );
   }

   try {
      std::ignore = tao::pq::result_traits< int >::from( "42x" );
      TEST_FAILED;
   }
   catch( const std::invalid_argument& ) {
   }
   try {
      std::ignore = tao::pq::result_traits< unsigned long long >::from( "18446744073709551616" );
      TEST_FAILED;
   }
   catch( const std::out_of_range& ) {
   }
   return 0;
}
