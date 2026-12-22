// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <array>
#include <concepts>
#include <cstddef>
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
static_assert( !tao::pq::result_type< std::list< std::string_view > > );
static_assert( !tao::pq::result_type< std::vector< const char* > > );
static_assert( !tao::pq::result_type< std::vector< std::optional< std::string_view > > > );
static_assert( !tao::pq::result_type< std::vector< std::list< std::string_view > > > );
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

   struct user_view
   {
      std::optional< std::string_view > name;
      int age;
   };

   struct label
   {
      std::string text;

      [[nodiscard]] auto to_taopq() const noexcept -> std::string_view
      {
         return text;
      }
   };

   struct label_view
   {
      std::string_view text;
   };

   struct length
   {
      std::size_t value;

      static auto from_taopq( const std::string_view text ) noexcept -> length
      {
         return { text.size() };
      }
   };

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

static_assert( tao::pq::result_type< example::user > );
static_assert( !tao::pq::result_type< example::user2 > );  // not registered

template<>
inline constexpr bool tao::pq::is_aggregate_result< example::user_view > = true;

template<>
inline constexpr char tao::pq::array_delimiter< example::label > = '|';

template<>
struct tao::pq::result_traits< example::label >
{
   static constexpr bool self_contained = true;

   static auto from( const char* text ) -> example::label
   {
      return { text };
   }
};

template<>
struct tao::pq::result_traits< example::label_view >
{
   static auto from( const char* text ) -> example::label_view
   {
      return { text };
   }
};

template<>
inline constexpr bool tao::pq::result_traits_self_contained< example::length > = true;

using tao::pq::self_contained_result_type;

static_assert( !self_contained_result_type< void > );
static_assert( self_contained_result_type< int > );
static_assert( self_contained_result_type< std::string > );
static_assert( self_contained_result_type< tao::pq::binary > );
static_assert( !self_contained_result_type< std::string_view > );
static_assert( !self_contained_result_type< const char* > );
static_assert( self_contained_result_type< std::vector< std::list< std::optional< std::string > > > > );
static_assert( self_contained_result_type< example::user > );
static_assert( !self_contained_result_type< example::user_view > );
static_assert( !self_contained_result_type< std::tuple< std::string_view > > );
static_assert( !self_contained_result_type< std::tuple< int, std::optional< example::user_view > > > );
static_assert( self_contained_result_type< std::vector< example::label > > );
static_assert( tao::pq::result_type< example::label_view > );
static_assert( !self_contained_result_type< example::label_view > );
static_assert( !tao::pq::result_type< std::vector< example::label_view > > );
static_assert( !tao::pq::result_traits< example::length >::self_contained );
static_assert( self_contained_result_type< example::length > );

template< typename Reader, typename T >
concept can_collect = requires( Reader& reader ) { reader.template as_container< std::vector< T > >(); };

template< typename Reader, typename T >
concept can_vector = requires( Reader& reader ) { reader.template vector< T >(); };

template< typename T, typename U >
concept can_copy_map = requires( tao::pq::table_reader& reader ) { reader.map< T, U >(); };

static_assert( can_collect< tao::pq::result, std::string_view > );
static_assert( can_vector< tao::pq::result, example::user_view > );
static_assert( can_collect< tao::pq::table_reader, example::user > );
static_assert( !can_collect< tao::pq::table_reader, std::string_view > );
static_assert( can_vector< tao::pq::table_reader, example::length > );
static_assert( !can_vector< tao::pq::table_reader, example::user_view > );
static_assert( !can_vector< tao::pq::table_reader, example::label_view > );
static_assert( can_copy_map< int, std::string > );
static_assert( !can_copy_map< std::string_view, int > );
static_assert( !can_copy_map< int, std::optional< const char* > > );

template< typename T >
void check_invalid_array( const char* input )
{
   try {
      std::ignore = tao::pq::result_traits< T >::from( input );
      TEST_FAILED;
   }
   catch( const std::invalid_argument& ) {
   }
}

auto main() -> int
{
   {
      using strings = std::vector< std::string >;
      using matrix = std::vector< strings >;
      using sets = std::vector< std::set< std::string > >;

      TEST_ASSERT( tao::pq::result_traits< strings >::from( "[0:1]={a,b}" ) == strings{ "a", "b" } );
      TEST_ASSERT( tao::pq::result_traits< strings >::from( "[-2147483648:-2147483648]={min}" ) == strings{ "min" } );
      TEST_ASSERT( tao::pq::result_traits< matrix >::from( "[2:3][-1:0]={{a,b},{c,d}}" ) == matrix{ { "a", "b" }, { "c", "d" } } );
      TEST_ASSERT( tao::pq::result_traits< sets >::from( "[0:1][4:5]={{a,a},{b,c}}" ) == sets{ { "a" }, { "b", "c" } } );

      for( const auto* input : { "[", "[]", "[0:1", "[:1]={a}", "[1:]={a}", "[1]={a}", "[1x:1]={a}", "[1:1x]={a}", "[0:0]{a}", "[0:0]=", "[0:0]={}", "[0:0]={a}x" } ) {
         check_invalid_array< strings >( input );
      }
      for( const auto* input : { "[1:0]={}", "[2:0]={a}", "[0:1]={a}", "[0:0]={a,b}", "[-2147483649:0]={a}", "[0:2147483648]={a}", "[-2147483648:2147483647]={a}" } ) {
         check_invalid_array< strings >( input );
      }
      check_invalid_array< strings >( "[0:0][1:1]={a}" );
      check_invalid_array< matrix >( "[0:0]={{a}}" );
      check_invalid_array< matrix >( "[0:1][1:1]={{a}}" );
      check_invalid_array< matrix >( "[0:0][1:2]={{a}}" );
      check_invalid_array< matrix >( "[0:1][1:2]={{a,b},{c}}" );
   }

   {
      using strings = std::vector< std::string >;
      using matrix = std::vector< strings >;
      using cube = std::vector< matrix >;
      using sets = std::vector< std::set< std::string > >;

      for( const auto* input : { "", "{", "{a", "{,}", "{,a}", "{a,}", "{a,,b}", "{a,", "{a{b}", "{{a,b}}", "{a,\"b\"c}", "{a\"b}", "{\"a}", "{a\\", "{\"a\\", "{a\\}", "{}x", "{a}x" } ) {
         check_invalid_array< strings >( input );
      }
      for( const auto* input : { "{a,b}", "{{a},b}", "{a,{b}}", "{{}}", "{{},{}}", "{{a},}", "{{a},{b,c}}", "{{a,b},{c}}" } ) {
         check_invalid_array< matrix >( input );
      }
      check_invalid_array< cube >( "{{{a},{b}},{{c,d},{e,f}}}" );
      check_invalid_array< cube >( "{{{a},{b}},{{c}}}" );
      check_invalid_array< sets >( "{{a,a},{b}}" );
      check_invalid_array< std::vector< example::label > >( "{a||b}" );

      TEST_ASSERT( tao::pq::result_traits< matrix >::from( "{}" ).empty() );
      const auto rows = tao::pq::result_traits< sets >::from( "{{a,a},{b,c}}" );
      TEST_ASSERT( rows.size() == 2 );
      TEST_ASSERT( rows.front().size() == 1 );
      TEST_ASSERT( rows.back().size() == 2 );
      const auto values = tao::pq::result_traits< cube >::from( "{{{a},{b}},{{c},{d}}}" );
      TEST_ASSERT( values.at( 1 ).at( 0 ).at( 0 ) == "c" );

      using nullable = std::vector< std::optional< std::string > >;
      const auto nulls = tao::pq::result_traits< nullable >::from( R"({NULL,"NULL",N\ULL,"N\ULL",""})" );
      TEST_ASSERT( nulls == nullable{ std::nullopt, "NULL", "NULL", "NULL", "" } );
      const auto escaped = tao::pq::result_traits< strings >::from( R"({a\,b,\{c\},d\"e,f\\g,"{h,i}","j\"k"})" );
      TEST_ASSERT( escaped == strings{ "a,b", "{c}", "d\"e", "f\\g", "{h,i}", "j\"k" } );
      const auto labels = tao::pq::result_traits< std::vector< example::label > >::from( "{a\\|b|c}" );
      TEST_ASSERT( labels.size() == 2 );
      TEST_ASSERT( labels.front().text == "a|b" );
   }

   {
      using strings = tao::pq::result_traits< std::vector< std::string > >;
      TEST_ASSERT( strings::from( "{a;b,c}" ) == std::vector< std::string >{ "a;b", "c" } );
      TEST_THROWS( strings::from( "{\"a\";\"b\"}" ) );

      using labels = std::vector< std::tuple< example::label > >;
      const auto values = tao::pq::result_traits< labels >::from( "{a;b,c|\"d|e\"}" );
      TEST_ASSERT( values.size() == 2 );
      TEST_ASSERT( std::get< 0 >( values.front() ).text == "a;b,c" );
      TEST_ASSERT( std::get< 0 >( values.back() ).text == "d|e" );
      const tao::pq::parameter_traits< labels > traits( values );
      TEST_ASSERT( std::string_view( traits.value< 0 >() ) == "{\"a;b,c\"|\"d|e\"}" );
   }

   {
      const auto lengths = tao::pq::result_traits< std::vector< example::length > >::from( "{one,two,three}" );
      TEST_ASSERT( lengths.size() == 3 );
      TEST_ASSERT( lengths.front().value == 3 );
      TEST_ASSERT( lengths.back().value == 5 );
   }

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
