// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/parameter_traits.hpp"
#include "utils/parameter_types.hpp"

#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <list>
#include <optional>
#include <ranges>
#include <set>
#include <source_location>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include <tao/pq/binary.hpp>
#include <tao/pq/chrono.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/parameter_traits_array.hpp>
#include <tao/pq/parameter_traits_optional.hpp>
#include <tao/pq/parameter_traits_pair.hpp>
#include <tao/pq/parameter_traits_tuple.hpp>

template<>
inline constexpr char tao::pq::array_delimiter< example::number< true, false > > = ';';

using code = std::array< char, 2 >;

template<>
inline constexpr bool tao::pq::is_array_parameter< code > = false;

template<>
inline constexpr char tao::pq::array_delimiter< code > = ';';

template<>
struct tao::pq::parameter_traits< code >
   : parameter_traits< std::string_view >
{
   explicit parameter_traits( const code& value )
      : parameter_traits< std::string_view >( std::string_view( value.data(), value.size() ) )
   {}
};

// The iterator can return the proxy tuple by value or by reference.
template< bool ByReference >
struct tuple_array
{
   using value_type = std::tuple< int >;
   using proxy = std::tuple< const int& >;

   struct iterator
   {
      using value_type = tuple_array::value_type;
      using difference_type = std::ptrdiff_t;

      const proxy* current;

      auto operator*() const noexcept -> std::conditional_t< ByReference, const proxy&, proxy >
      {
         return *current;
      }

      auto operator++() noexcept -> iterator&
      {
         ++current;
         return *this;
      }

      void operator++( int ) noexcept
      {
         ++current;
      }

      auto operator==( const iterator& ) const noexcept -> bool = default;
   };

   static constexpr int first = 1;
   static constexpr int second = 2;
   std::array< proxy, 2 > values{ std::tie( first ), std::tie( second ) };

   auto begin() const noexcept -> iterator
   {
      return { values.data() };
   }

   auto end() const noexcept -> iterator
   {
      return { values.data() + values.size() };
   }
};

template< bool ByReference >
inline constexpr bool tao::pq::is_array_parameter< tuple_array< ByReference > > = true;

// Distinguish the iterator's proxy from the declared std::tuple<int> value type.
template<>
inline constexpr char tao::pq::array_delimiter< std::tuple< const int& > > = ';';

namespace
{
   using namespace tao::pq::test;
   using tao::pq::as_array;
   using tao::pq::oid;
   using tao::pq::parameter_traits;
   using tao::pq::parameter_type;
   using tao::pq::internal::is_valid_array_delimiter;

   static_assert( is_valid_array_delimiter( ';' ) );
   static_assert( is_valid_array_delimiter( '\x7f' ) );
   static_assert( !is_valid_array_delimiter( '\0' ) );
   static_assert( !is_valid_array_delimiter( '{' ) && !is_valid_array_delimiter( '}' ) );
   static_assert( !is_valid_array_delimiter( '"' ) && !is_valid_array_delimiter( '\\' ) );
   // With 'U' as a separator, {NULL} could also mean the two strings N and LL.
   static_assert( !is_valid_array_delimiter( 'N' ) );
   static_assert( !is_valid_array_delimiter( 'U' ) );
   static_assert( !is_valid_array_delimiter( 'L' ) );
   static_assert( is_valid_array_delimiter( 'u' ) );
   static_assert( !is_valid_array_delimiter( '\x80' ) );
   static_assert( !is_valid_array_delimiter( '\xff' ) );

   template< typename R >
   concept array_argument = requires( R&& r ) { as_array( std::forward< R >( r ) ); };

   using view = decltype( std::views::iota( 0, 5 ) );
   static_assert( array_argument< view > && !parameter_type< view > );
   static_assert( check_array< view, false >() );
   static_assert( array_argument< std::vector< bool > > );
   static_assert( !array_argument< int > );
   static_assert( !array_argument< tao::pq::binary > );
   static_assert( !array_argument< tao::pq::binary_view > );
   static_assert( !array_argument< std::vector< tao::pq::parameter > > );
   static_assert( !array_argument< std::vector< std::pair< int, int > > > );
   static_assert( check_argument< std::vector< example::rvalue_only >, calls{} >() );
   static_assert( !array_argument< std::vector< example::rvalue_only > > );
   static_assert( check_array< example::number< false, true >, false >() );
   static_assert( check_array< std::pair< int, int >, false >() );
   static_assert( check_array< std::vector< std::pair< int, int > >, false >() );
   static_assert( !parameter_type< std::array< const std::pair< int, int >, 2 > > );
   static_assert( !parameter_type< std::set< std::pair< int, double > > > );
   static_assert( !parameter_type< std::set< std::tuple<> > > );
   static_assert( !parameter_type< std::set< std::tuple< bool, int, double > > > );
   static_assert( !parameter_type< std::array< volatile char[ 4 ], 2 > > );
   static_assert( !parameter_type< std::span< volatile char[ 4 ] > > );

   // The direct traits own the text and support nesting. The traits of an
   // already encoded array borrow its text and cannot write another dimension.
   template< oid Type = oid::invalid, typename R >
   void check_array_encoding( R&& input, const std::string_view text, const std::source_location location = std::source_location::current() )
   {
      using container = std::remove_cvref_t< R >;
      using encoded = decltype( as_array( input ) );
      static_assert( tao::pq::is_array_parameter< container > );
      static_assert( check_scalar_arguments< container >() );
      static_assert( check_text_traits< container, Type, true >() );
      static_assert( !std::is_nothrow_constructible_v< parameter_traits< container >, const container& > );
      static_assert( std::copyable< encoded > && !std::constructible_from< encoded, std::string > );
      static_assert( check_scalar_arguments< encoded, false >() );
      static_assert( check_text_traits< encoded, Type, false >() );
      static_assert( std::is_nothrow_constructible_v< parameter_traits< encoded >, const encoded& > );

      const auto expected = plain_text_column( text, Type );
      check_encoding( as_array( input ), std::array{ expected }, std::nullopt, location );
      check_column< 0 >( parameter_traits< container >( std::forward< R >( input ) ), expected );
   }

   void check_containers()
   {
      static_assert( parameter_type< std::array< int, 42 > > );
      static_assert( parameter_type< std::array< std::string, 42 > > );
      static_assert( parameter_type< std::vector< unsigned long long > > );
      check_array_encoding( std::vector< int >{}, "{}" );
      check_array_encoding( std::array< const int, 2 >{ 1, 2 }, "{1,2}" );
      check_array_encoding( std::vector< bool >{ true, false }, "{TRUE,FALSE}" );
      check_array_encoding( std::list< std::string_view >{ "", "NULL" }, R"({"","NULL"})" );
      check_array_encoding( std::set< std::tuple< int > >{ { 2 }, { 1 } }, "{1,2}" );
      check_array_encoding( std::unordered_set< char >{ 'x' }, R"({"x"})" );
      check_array_encoding( std::vector< std::set< double > >{ { 2, 1 }, { 4, 3 } }, "{{1,2},{3,4}}" );
      check_array_encoding( std::set< std::vector< double > >{ { 2, 1 }, { 4, 3 } }, "{{2,1},{4,3}}" );

      // A span still yields mutable references when the span itself is const.
      std::array< example::const_input, 1 > values;
      check_array_encoding( std::span{ values }, "{42}" );
      check_array_encoding( std::span< const example::const_input >( values ), "{42}" );

      const tuple_array< false > tuples;
      check_column< 0 >( parameter_traits< tuple_array< false > >( tuples ), plain_text_column( "{1,2}" ) );
      constexpr std::array expected{ plain_text_column( "{1;2}" ) };
      check_encoding( as_array( std::ranges::subrange( tuples ) ), expected );
      check_encoding( as_array( tuples ), expected );
      check_encoding( as_array( tuple_array< true >{} ), expected );
      tao::pq::parameter params;
      params.bind( tuples );
      TEST_ASSERT( params.size() == 1 );
   }

   void check_types()
   {
      using ids = std::vector< oid >;
      using encoded_ids = decltype( as_array( std::views::empty< oid > ) );
      static_assert( parameter_traits< encoded_ids >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::array< ids, 2 > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::optional< ids > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::optional< encoded_ids > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::vector< double > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::string > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::tuple< int > > >::type< 0 >() == oid::invalid );

      check_array_encoding< oid::oid_array >( ids{}, "{}" );
      check_array_encoding< oid::oid_array >( std::vector< std::optional< oid > >( 2 ), "{NULL,NULL}" );
      check_array_encoding< oid::oid_array >( std::vector< std::tuple< oid > >{ { oid::int4 } }, "{23}" );
      using row = std::array< const oid, 2 >;
      check_array_encoding< oid::oid_array >( std::array< const row, 1 >{ row{ oid::int4, oid::text } }, "{{23,25}}" );
      check_array_encoding< oid::oid_array >( std::span< const oid >{}, "{}" );
      check_array_encoding< oid::oid_array >( std::list< oid >{ oid::text, oid::int4 }, "{25,23}" );
      check_array_encoding< oid::oid_array >( std::set< oid >{ oid::text, oid::int4 }, "{23,25}" );
      check_array_encoding< oid::oid_array >( std::unordered_set< oid >{ oid::int4 }, "{23}" );

      constexpr std::array missing{ column{ oid::oid_array, 0, 0, std::nullopt, R"(\N)" } };
      // A temporary in check_encoding() triggers GCC's -Wmaybe-uninitialized in the optional destructor.
      const parameter_traits< std::optional< ids > > null_ids( std::optional< ids >{} );
      check_column< 0 >( null_ids, missing[ 0 ] );
      check_element( null_ids, "NULL" );
      check_encoding( std::optional< encoded_ids >{}, missing );

      // Array type selection must never evaluate runtime scalar metadata.
      check_array_encoding( std::vector< example::throwing_metadata >( 1 ), "{42}" );
      check_array_encoding( std::vector< std::tuple< example::throwing_metadata > >( 1 ), "{42}" );

      using namespace std::chrono;
      using dates = std::vector< std::vector< std::optional< year_month_day > > >;
      check_array_encoding< oid::date_array >( dates{ { 2024y / February / 29, std::nullopt } }, R"({{"2024-02-29",NULL}})" );
      static_assert( parameter_traits< std::vector< hh_mm_ss< seconds > > >::type< 0 >() == oid::time_array );
      static_assert( parameter_traits< std::vector< sys_seconds > >::type< 0 >() == oid::timestamptz_array );
      static_assert( parameter_traits< std::vector< local_seconds > >::type< 0 >() == oid::timestamp_array );
      static_assert( parameter_traits< std::vector< seconds > >::type< 0 >() == oid::interval_array );
   }

   void check_delimiters()
   {
      // Each fixed-size code is one scalar, even inside a multidimensional array.
      using codes = std::vector< code >;
      const codes pair{ { 'A', 'B' }, { 'C', 'D' } };
      check_array_encoding( std::vector< codes >{ pair, pair }, R"({{"AB";"CD"};{"AB";"CD"}})" );
      check_encoding( as_array( pair.front() ), std::array{ plain_text_column( R"({"A","B"})" ) } );

      // Only the scalar provides the delimiter. Its traits are immovable and lack copy_to().
      using number = example::number< true, false >;
      using cell = std::optional< std::tuple< number > >;
      using matrix = std::vector< std::array< cell, 2 > >;
      const matrix values{ { cell{ number{ 1 } }, std::nullopt }, { cell{ number{ 3 } }, cell{ number{ 4 } } } };
      check_array_encoding( values, "{{1;NULL};{3;4}}" );
      check_encoding( as_array( values | std::views::reverse ), std::array{ plain_text_column( "{{3;4};{1;NULL}}" ) } );

#if __cpp_lib_optional >= 202506L
      using reference = std::optional< number& >;
      using const_reference = std::optional< const number& >;
      static_assert( tao::pq::array_delimiter< reference > == ';' );
      static_assert( tao::pq::array_delimiter< const_reference > == ';' );

      number first{ 1 };
      const number second{ 2 };
      check_array_encoding( std::array< reference, 2 >{ first, std::nullopt }, "{1;NULL}" );
      const std::array< std::tuple< const_reference >, 2 > row{ const_reference{ first }, const_reference{ second } };
      check_array_encoding( std::array{ row, row }, "{{1;2};{1;2}}" );
#endif
   }

   template< typename T >
   void check_storage( T input, const column& expected, const std::string_view element )
   {
      using traits = parameter_traits< T >;
      using encoded = decltype( as_array( input ) );
      std::optional< traits > direct;
      std::optional< encoded > snapshot;
      {
         const traits original( input );
         const auto array = as_array( input );
         input.clear();
         check_column< 0 >( original, expected );
         check_encoding( array, std::array{ expected } );
         direct.emplace( original );
         snapshot.emplace( array );
      }
      const traits moved( std::move( *direct ) );
      const encoded array( std::move( *snapshot ) );
      direct.reset();
      snapshot.reset();
      check_column< 0 >( moved, expected );
      check_element( moved, element );
      check_encoding( array, std::array{ expected } );
   }

   void check_escaping()
   {
      check_storage( std::vector{ 1, 2 }, plain_text_column( "{1,2}" ), R"("{1,2}")" );

      // SQL array elements and COPY fields each add their own layer of escaping.
      const std::vector< std::optional< std::string > > values{ "a\"", "b\\", "\t", "NULL", std::nullopt };
      constexpr column text{ oid::invalid, 0, 0, R"({"a\"","b\\",")"
                                                 "\t"
                                                 R"(","NULL",NULL})",
                             R"({"a\\"","b\\\\","\)"
                             "\t"
                             R"(","NULL",NULL})" };
      check_storage( values, text, R"("{\"a\\\"\",\"b\\\\\",\")"
                                   "\t"
                                   R"(\",\"NULL\",NULL}")" );

      using tao::pq::binary;
      const std::vector< binary > bytes{ {}, { std::byte{ 0 }, std::byte{ 0xff } } };
      constexpr column bytea{ oid::bytea_array, 0, 0, R"({\\x,\\x00ff})", R"({\\\\x,\\\\x00ff})" };
      check_storage( bytes, bytea, R"("{\\\\x,\\\\x00ff}")" );
   }

   void check_invalid_range( auto& input )
   {
      try {
         (void)as_array( input );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
      }
   }

   void check_invalid_array( auto& input )
   {
      check_invalid_text( input );
      check_invalid_range( input );
   }

   void check_buffers()
   {
      check_array_encoding( std::array< const char[ 4 ], 2 >{ "abc", "d,e" }, R"({"abc","d,e"})" );
      std::array< char[ 4 ], 2 > buffers{ "a", "b,c" };
      check_array_encoding( buffers, R"({"a","b,c"})" );
      check_invalid_array( std::as_const( buffers ) );
      buffers[ 1 ][ 3 ] = 'd';
      check_invalid_array( buffers );

      // A single-column composite can itself be an array element.
      std::array< std::optional< std::tuple< char[ 4 ] > >, 2 > values;
      auto& first = std::get< 0 >( values.front().emplace() );
      first[ 0 ] = 'a';
      check_array_encoding( values, R"({"a",NULL})" );
      check_invalid_array( std::as_const( values ) );
      first[ 1 ] = first[ 2 ] = first[ 3 ] = 'b';
      check_invalid_array( values );

      const std::vector< char > invalid{ '\xc3', '\xa9' };
      const std::vector< std::string > embedded{ "ok", std::string( "a\0b", 3 ) };
      check_invalid_array( invalid );
      check_invalid_array( embedded );
   }

   void check_ranges()
   {
      check_encoding( as_array( std::views::empty< int > ), std::array{ plain_text_column( "{}" ) } );
      check_encoding( as_array( std::views::iota( 1, 4 ) ), std::array{ plain_text_column( "{1,2,3}" ) } );
      check_encoding( as_array( std::string( "abc" ) ), std::array{ plain_text_column( R"({"a","b","c"})" ) } );
      check_invalid_range( "abc" );  // The range includes the terminating NUL.
      char buffers[ 2 ][ 8 ]{ "a", "b,c" };
      check_encoding( as_array( buffers ), std::array{ plain_text_column( R"({"a","b,c"})" ) } );

      std::istringstream input( "1 2 3 4" );
      int reads = 0;
      auto values = std::views::istream< int >( input ) | std::views::transform( [ & ]( const int n ) {
                       ++reads;
                       if( n == 3 ) {
                          throw std::runtime_error( "iterator failure" );
                       }
                       return n;
                    } );
      try {
         (void)as_array( values );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "iterator failure" );
      }
      TEST_ASSERT( reads == 3 );
      check_encoding( as_array( values ), std::array{ plain_text_column( "{4}" ) } );
      TEST_ASSERT( reads == 4 );
   }
}  // namespace

auto main() -> int
{
   check_containers();
   check_types();
   check_delimiters();
   check_escaping();
   check_buffers();
   check_ranges();
}
