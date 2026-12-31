// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

namespace example
{
   struct user
   {
      int id;
      std::string name;
   };

   struct counted
   {
      static inline int conversions = 0;
      std::unique_ptr< int > value;
   };

   struct unsupported
   {};
}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

// Borrow the first character directly from the field's text.
template<>
struct tao::pq::result_traits< const char& >
{
   static auto from( const char* text ) -> const char&
   {
      return *text;
   }
};

template<>
struct tao::pq::result_traits< example::counted >
{
   static constexpr bool self_contained = true;

   static auto from( const char* text ) -> example::counted
   {
      ++example::counted::conversions;
      if( std::string_view( text ) == "reject" ) {
         throw std::invalid_argument( "rejected value" );
      }
      return { std::make_unique< int >( tao::pq::result_traits< int >::from( text ) ) };
   }
};

namespace
{
   namespace pq = tao::pq;
   using pq::internal::expect;

   // clang-format off
   template< typename Iterator >
   concept read_only_iterator = !std::indirectly_swappable< Iterator > &&
                                !std::indirectly_writable< Iterator, std::iter_value_t< Iterator > > &&
                                !std::permutable< Iterator >;

   template< typename Iterator >
   concept indexed_iterator = std::random_access_iterator< Iterator > &&
                              read_only_iterator< Iterator > &&
                              std::same_as< typename std::iterator_traits< Iterator >::iterator_category, std::input_iterator_tag >;

   template< typename Range, typename Value >
   concept read_only_range = std::ranges::input_range< Range > &&
                             std::ranges::common_range< Range > &&
                             std::same_as< std::ranges::iterator_t< Range >, typename Range::const_iterator > &&
                             std::same_as< typename Range::const_iterator::value_type, Value > &&
                             std::same_as< std::ranges::range_reference_t< Range >, Value > &&
                             read_only_iterator< typename Range::const_iterator > &&
                             std::is_trivially_copyable_v< typename Range::const_iterator > &&
                             std::is_nothrow_copy_constructible_v< typename Range::const_iterator > &&
                             std::is_nothrow_move_constructible_v< typename Range::const_iterator > &&
                             std::is_nothrow_swappable_v< typename Range::const_iterator >;

   template< typename Range, typename Value >
   concept indexed_range = read_only_range< Range, Value > &&
                           std::same_as< typename Range::value_type, Value > &&
                           std::same_as< typename Range::size_type, std::size_t > &&
                           std::same_as< typename Range::difference_type, std::ranges::range_difference_t< Range > > &&
                           std::same_as< typename Range::iterator, typename Range::const_iterator > &&
                           std::same_as< typename Range::reference, std::ranges::range_reference_t< Range > > &&
                           std::same_as< typename Range::const_reference, std::ranges::range_reference_t< const Range > > &&
                           std::same_as< typename Range::reverse_iterator, typename Range::const_reverse_iterator > &&
                           ( sizeof( typename Range::const_reverse_iterator ) == sizeof( typename Range::const_iterator ) ) &&
                           indexed_iterator< typename Range::const_iterator > &&
                           indexed_iterator< typename Range::const_reverse_iterator > &&
                           std::ranges::random_access_range< const Range > &&
                           std::ranges::sized_range< const Range > &&
                           !std::ranges::contiguous_range< Range > &&
                           !std::ranges::output_range< Range, Value >;
   // clang-format on

   static_assert( std::is_final_v< pq::row > );
   static_assert( !std::default_initializable< pq::row > );
   static_assert( !std::constructible_from< pq::row, const pq::result&, std::size_t, std::size_t, std::size_t > );
   static_assert( std::copyable< pq::row > );
   static_assert( std::is_final_v< pq::field > );
   static_assert( !std::constructible_from< pq::field, const pq::row&, std::size_t > );
   static_assert( std::copyable< pq::field > );
   static_assert( std::is_final_v< pq::table_field > );
   static_assert( !std::constructible_from< pq::table_field, const pq::table_row&, std::size_t > );
   static_assert( std::copyable< pq::table_field > );
   static_assert( std::is_final_v< pq::table_row > );
   static_assert( !std::default_initializable< pq::table_row > );
   static_assert( !std::constructible_from< pq::table_row, pq::table_reader&, std::size_t, std::size_t > );
   static_assert( std::copyable< pq::table_row > );

   static_assert( indexed_range< pq::result, pq::row > );
   static_assert( indexed_range< pq::row, pq::field > );
   static_assert( indexed_range< pq::table_row, pq::table_field > );
   static_assert( read_only_range< pq::table_reader, pq::table_row > );
   static_assert( !std::ranges::forward_range< pq::table_reader > );
   static_assert( !std::ranges::sized_range< pq::table_reader > );

   static_assert( std::ranges::borrowed_range< pq::row > );
   static_assert( std::ranges::borrowed_range< pq::table_row > );
   static_assert( !std::ranges::borrowed_range< pq::result > );
   static_assert( !std::ranges::borrowed_range< pq::table_reader > );
   static_assert( std::ranges::view< pq::row > );
   static_assert( std::ranges::view< pq::table_row > );
   static_assert( !std::ranges::view< pq::result > );
   static_assert( !std::ranges::view< pq::table_reader > );

   static_assert( sizeof( pq::result::const_iterator ) <= ( 2 * sizeof( void* ) ) );
   static_assert( sizeof( pq::row::const_iterator ) <= sizeof( pq::field ) );
   static_assert( sizeof( pq::table_row::const_iterator ) <= sizeof( pq::table_field ) );
   static_assert( sizeof( pq::table_reader::const_iterator ) == sizeof( void* ) );

   template< typename R, typename... Ts >
   concept can_iterate = requires( R&& r ) { std::forward< R >( r ).template iter< Ts... >(); };

   template< typename R >
   consteval auto check_iteration_elements() -> bool
   {
      using view = decltype( std::declval< R >().template iter< const int, std::string_view >() );
      static_assert( std::same_as< std::ranges::range_reference_t< view >, std::tuple< const int, std::string_view > > );
      static_assert( can_iterate< R, int, const int, const std::string > );
      static_assert( can_iterate< R, std::tuple< const int > > );
      static_assert( !can_iterate< R, const int > );
      static_assert( !can_iterate< R, int, void > );
      static_assert( !can_iterate< R, const int&, int > );
      return true;
   }

   static_assert( check_iteration_elements< const pq::result& >() );
   static_assert( check_iteration_elements< pq::result >() );
   static_assert( check_iteration_elements< pq::table_reader& >() );

   static_assert( can_iterate< pq::result&, int > );
   static_assert( can_iterate< const pq::result&, int, std::string_view > );
   static_assert( !can_iterate< pq::result& > );
   static_assert( !can_iterate< pq::result&, example::unsupported > );
   static_assert( !can_iterate< pq::result&, int, example::unsupported > );
   static_assert( can_iterate< pq::result, int > );
   static_assert( !can_iterate< const pq::result, std::string_view > );
   static_assert( can_iterate< pq::result, int, std::string > );
   static_assert( !can_iterate< const pq::result, int, std::string_view > );

   template< typename R >
   consteval auto check_typed_view() -> bool
   {
      using view = decltype( std::declval< R >().template iter< int, std::string_view >() );
      static_assert( std::ranges::view< view > );
      static_assert( std::copyable< view > == std::is_lvalue_reference_v< R > );
      static_assert( std::ranges::random_access_range< const view > );
      static_assert( std::ranges::sized_range< const view > );
      static_assert( std::ranges::common_range< const view > );
      static_assert( !std::ranges::borrowed_range< view > );
      static_assert( std::same_as< std::ranges::range_reference_t< const view >, std::tuple< int, std::string_view > > );
      return true;
   }

   static_assert( check_typed_view< const pq::result& >() );
   static_assert( check_typed_view< pq::result >() );

   static_assert( !can_iterate< pq::table_reader& > );
   static_assert( !can_iterate< pq::table_reader&, example::unsupported > );
   static_assert( !can_iterate< pq::table_reader&, int, example::unsupported > );
   static_assert( !can_iterate< pq::nonblocking_table_reader&, int > );

   using copy_view = decltype( std::declval< pq::table_reader& >().iter< int, std::string_view >() );
   static_assert( std::ranges::view< copy_view > );
   static_assert( std::ranges::input_range< const copy_view > );
   static_assert( !std::ranges::forward_range< copy_view > );
   static_assert( !std::ranges::sized_range< copy_view > );
   static_assert( !std::ranges::borrowed_range< copy_view > );
   static_assert( std::same_as< std::ranges::range_reference_t< const copy_view >, std::tuple< int, std::string_view > > );

   void check_const_elements( const auto& source )
   {
      using pair = std::pair< const int, std::string >;
      using tuple = std::tuple< int, const std::string >;
      TEST_ASSERT( source.template pair< const int, std::string >() == pair( 1, "Ada" ) );
      TEST_ASSERT( source.template tuple< int, const std::string >() == tuple( 1, "Ada" ) );
   }

   void check_typed_views( pq::connection& c )
   {
      const auto empty = c.execute( "SELECT 1, 2 WHERE FALSE" );
      TEST_ASSERT( empty.iter< int, int >().empty() );
      expect< pq::result_error >( [ & ] { return empty.iter< int >(); } );
      expect< pq::result_error >( [ & ] { return empty.iter< int, int, int >(); } );

      const auto first = c.execute( "SELECT 1, 'Ada'" );
      check_const_elements( first );
      check_const_elements( first[ 0 ] );
      TEST_ASSERT( first.iter< const int, std::string_view >().front() == first.as< std::tuple< const int, std::string_view > >() );

      const auto rows = c.execute( "VALUES (1, 'Ada'), (2, 'Grace') ORDER BY 1" );
      const auto users = rows.iter< example::user >();
      TEST_ASSERT( ( users.size() == 2 ) && ( users.front().id == 1 ) && ( users.back().name == "Grace" ) );
      const auto pairs = rows.iter< std::pair< int, std::string > >();
      TEST_ASSERT( ( pairs[ 1 ].first == 2 ) && ( pairs[ 1 ].second == "Grace" ) );
      const auto tuples = rows.iter< std::tuple< int, std::string_view > >();
      TEST_ASSERT( std::ranges::equal( tuples, rows.iter< int, std::string_view >() ) );
      std::size_t index = 0;
      for( const auto [ id, name ] : rows.iter< int, std::string_view >() ) {
         TEST_ASSERT( id == rows[ index ].get< int >( 0 ) );
         TEST_ASSERT( name.data() == rows.get( index, 1 ) );
         ++index;
      }
      TEST_ASSERT( index == 2 );

      const auto nullable = c.execute( "SELECT 1, 'Ada', NULL::integer" );
      const auto [ id, name, age ] = nullable.iter< int, std::string, std::optional< int > >().front();
      TEST_ASSERT( ( id == 1 ) && ( name == "Ada" ) && !age );
      const auto [ user, years ] = nullable.iter< example::user, std::optional< int > >().front();
      TEST_ASSERT( ( user.name == "Ada" ) && !years );
      expect< pq::result_error >( [ & ] { return nullable.iter< int, int >(); } );

      const auto numbers = c.execute( "SELECT generate_series(1,5)" );
      const auto values = numbers.iter< int >();
      static_assert( std::same_as< std::ranges::range_reference_t< decltype( values ) >, int > );
      TEST_ASSERT( ( values[ 2 ] == 3 ) && ( ( values.end() - values.begin() ) == 5 ) );
      auto even = values | std::views::reverse | std::views::filter( []( const int n ) { return ( n % 2 ) == 0; } );
      TEST_ASSERT( std::ranges::equal( even, std::array{ 4, 2 } ) );
   }

   void check_owning_views( pq::connection& c )
   {
      expect< pq::result_error >( [ & ] { return c.execute( "SELECT 1 WHERE FALSE" ).iter< int, int >(); } );

      const auto users = c.execute( "VALUES (1, 'Ada'), (2, 'Grace') ORDER BY 1" ).iter< int, std::string_view >();
      const auto [ id, name ] = users.back();
      TEST_ASSERT( ( id == 2 ) && ( name == "Grace" ) );
      TEST_ASSERT( std::get< 1 >( users.front() ) == "Ada" );

      auto rows = c.execute( "SELECT 'Ada'" );
      const auto names = std::move( rows ).iter< std::string_view >();
      TEST_ASSERT( names.front().data() == rows.get( 0, 0 ) );
      rows = c.execute( "SELECT 'Grace'" );
      TEST_ASSERT( names.front() == "Ada" );
   }

   void check_reference_identity( pq::connection& c )
   {
      const auto rows = c.execute( "VALUES ('Ada'), ('Grace') ORDER BY 1" );
      const auto initials = rows.iter< const char& >();
      const auto& first = *initials.begin();
      const auto& second = initials[ 1 ];
      TEST_ASSERT( &first == rows.get( 0, 0 ) );
      TEST_ASSERT( &second == rows.get( 1, 0 ) );

      pq::table_reader reader( c.direct(), "COPY (VALUES ('Ada'), ('Grace') ORDER BY 1) TO STDOUT" );
      std::size_t count = 0;
      for( const auto& initial : reader.iter< const char& >() ) {
         TEST_ASSERT( &initial == reader.row().get( 0 ) );
         ++count;
      }
      TEST_ASSERT( count == rows.size() );
   }

   void check_lazy_conversion( pq::connection& c )
   {
      using example::counted;
      static_assert( !std::copy_constructible< counted > );
      const auto rows = c.execute( "VALUES (1, '1'), (2, '2'), (3, 'reject'), (4, '4') ORDER BY 1" );
      counted::conversions = 0;
      const auto values = rows.iter< int, counted >();
      auto it = values.begin();
      ++it;
      TEST_ASSERT( ( values.size() == 4 ) && ( counted::conversions == 0 ) );
      const auto [ id, item ] = *it;
      TEST_ASSERT( ( id == 2 ) && ( *item.value == 2 ) && ( counted::conversions == 1 ) );
      TEST_ASSERT( ( *std::get< 1 >( *it ).value == 2 ) && ( counted::conversions == 2 ) );
      ++it;
      expect< std::invalid_argument >( [ & ] { return *it; } );
      TEST_ASSERT( counted::conversions == 3 );
      ++it;
      TEST_ASSERT( ( *std::get< 1 >( *it ).value == 4 ) && ( counted::conversions == 4 ) );

      const auto text = c.execute( "VALUES ('1'), ('reject'), ('3')" );
      counted::conversions = 0;
      for( const auto value : text.iter< counted >() ) {
         TEST_ASSERT( *value.value == 1 );
         break;
      }
      TEST_ASSERT( counted::conversions == 1 );
      const auto numbers = text.iter< int >();
      expect< pq::conversion_error >( [ & ] { return numbers[ 1 ]; } );
      TEST_ASSERT( ( numbers[ 2 ] == 3 ) && ( text[ 1 ].as< std::string >() == "reject" ) );

      const auto last = numbers | std::views::drop( 2 );
      TEST_ASSERT( last.front() == 3 );
      TEST_ASSERT( numbers.front() == 1 );
   }

   void check_typed_copy( pq::connection& c )
   {
      constexpr auto users = "COPY (VALUES (1, 'Ada'), (2, 'Grace') ORDER BY 1) TO STDOUT";
      {
         pq::table_reader reader( c.direct(), users );
         const auto rows = reader.iter< const int, std::string_view >();
         TEST_ASSERT( !reader.has_row() );
         const auto [ id, name ] = *rows.begin();
         TEST_ASSERT( ( id == 1 ) && ( name == "Ada" ) && ( name.data() == reader.row().get( 1 ) ) );
         check_const_elements( reader.row() );
         // Every begin() reads the next row, even through a different view.
         const auto people = reader.iter< example::user >();
         const auto person = *people.begin();
         TEST_ASSERT( rows.begin() == rows.end() );
         TEST_ASSERT( ( person.id == 2 ) && ( person.name == "Grace" ) );
      }
      {
         pq::table_reader reader( c.direct(), "COPY (VALUES ('1'), ('reject'), ('3')) TO STDOUT" );
         example::counted::conversions = 0;
         const auto values = reader.iter< example::counted >();
         auto it = values.begin();
         TEST_ASSERT( reader.has_row() && ( example::counted::conversions == 0 ) );
         TEST_ASSERT( *( *it ).value == 1 );
         TEST_ASSERT( ( *( *it ).value == 1 ) && ( example::counted::conversions == 2 ) );
         ++it;
         TEST_ASSERT( example::counted::conversions == 2 );
         expect< std::invalid_argument >( [ & ] { return *it; } );
         TEST_ASSERT( reader.row().as< std::string_view >() == "reject" );
         ++it;
         TEST_ASSERT( ( *( *it ).value == 3 ) && ( example::counted::conversions == 4 ) );
         TEST_ASSERT( ++it == values.end() );
      }
      {
         pq::table_reader reader( c.direct(), "COPY (VALUES (NULL::int), (42)) TO STDOUT" );
         const auto numbers = reader.iter< int >();
         auto it = numbers.begin();
         expect< pq::conversion_error >( [ & ] { return *it; } );
         TEST_ASSERT( !reader.row().as< std::optional< int > >() );
         const auto remaining = reader.iter< std::optional< int > >();
         TEST_ASSERT( *remaining.begin() == 42 );
         reader.cancel();
         TEST_ASSERT( remaining.begin() == remaining.end() );
      }
      {
         pq::table_reader reader( c.direct(), users );
         pq::parameter params;
         params.bind_range( reader.iter< int, std::string_view >() );
         TEST_ASSERT( c.execute( "SELECT $1::int = 1 AND $2::text = 'Ada' AND $3::int = 2 AND $4::text = 'Grace'", params ).as< bool >() );
      }
      {
         pq::table_reader reader( c.direct(), "COPY (SELECT generate_series(1, 5)) TO STDOUT" );
         const auto squares = pq::as_array( reader.iter< int >()
                                            | std::views::filter( []( const int n ) { return ( n % 2 ) == 0; } )
                                            | std::views::transform( []( const int n ) { return n * n; } ) );
         TEST_ASSERT( c.execute( "SELECT $1::int[]", squares ).as< std::vector< int > >() == std::vector< int >{ 4, 16 } );
      }
   }

   void check_copy_views( pq::connection& c )
   {
      constexpr auto sql = "COPY (SELECT generate_series(1, 4)) TO STDOUT";
      {
         pq::table_reader reader( c.direct(), sql );
         const auto values = reader.iter< int >();
         auto none = values | std::views::take( 0 );
         TEST_ASSERT( none.begin() == none.end() );
         TEST_ASSERT( reader.row().as< int >() == 1 );
         TEST_ASSERT( std::ranges::equal( values | std::views::take( 2 ), std::array{ 2, 3 } ) );
         TEST_ASSERT( reader.row().as< int >() == 4 );
         TEST_ASSERT( values.begin() == values.end() );
      }
      {
         pq::table_reader reader( c.direct(), sql );
         auto none = reader | std::views::take( 0 );
         TEST_ASSERT( !reader.has_row() );
         TEST_ASSERT( none.begin() == none.end() );
         TEST_ASSERT( reader.has_row() && ( reader.row().as< int >() == 1 ) );
         TEST_ASSERT( reader.vector< int >() == std::vector< int >{ 2, 3, 4 } );
      }
      {
         pq::table_reader reader( c.direct(), sql );
         int count = 0;
         for( const auto row : reader | std::views::take( 2 ) ) {
            ++count;
            TEST_ASSERT( row.as< int >() == count );
         }
         // The final increment fetched the third row without yielding it.
         TEST_ASSERT( ( count == 2 ) && reader.has_row() );
         TEST_ASSERT( reader.row().as< int >() == 3 );
         TEST_ASSERT( reader.vector< int >() == std::vector< int >{ 4 } );
      }
      {
         pq::table_reader reader( c.direct(), sql );
         for( int i = 0; ( i < 2 ) && reader.get_row(); ++i ) {
            TEST_ASSERT( reader.row().as< int >() == ( i + 1 ) );
         }
         TEST_ASSERT( reader.vector< int >() == std::vector< int >{ 3, 4 } );
      }
   }

   void check_positions( const auto& range )
   {
      const auto first = range.cbegin();
      const auto last = range.cend();
      TEST_ASSERT( first == range.begin() );
      TEST_ASSERT( last == range.end() );
      TEST_ASSERT( first < last );
      TEST_ASSERT( ( last - first ) == 3 );
      TEST_ASSERT( ( first - last ) == -3 );
      TEST_ASSERT( std::ranges::distance( range ) == 3 );
      TEST_ASSERT( ( first + 2 ) == ( 2 + first ) );
      TEST_ASSERT( ( last - 1 ) == ( first + 2 ) );
      auto reverse = range.crbegin();
      TEST_ASSERT( reverse == range.rbegin() );
      TEST_ASSERT( range.crend() == range.rend() );
      TEST_ASSERT( reverse.base() == last );
      TEST_ASSERT( range.rend().base() == first );
      TEST_ASSERT( ( range.rend() - reverse ) == 3 );
      TEST_ASSERT( ( ++reverse ).base() == ( last - 1 ) );
      TEST_ASSERT( ( reverse + 2 ) == range.crend() );
      TEST_ASSERT( range.rbegin() < reverse );
      TEST_ASSERT( reverse < range.rend() );
      TEST_ASSERT( ( --reverse ).base() == last );
      TEST_ASSERT( ( range.rend() - 1 ).base() == ( first + 1 ) );

      auto it = last;
      auto copy = first;
      static_assert( noexcept( std::ranges::swap( it, copy ) ) );
      std::ranges::swap( it, copy );
      TEST_ASSERT( copy == last );
      TEST_ASSERT( it++ == first );
      TEST_ASSERT( ++it == ( last - 1 ) );
      TEST_ASSERT( it-- == ( last - 1 ) );
      TEST_ASSERT( --it == first );
      it -= -3;
      TEST_ASSERT( it == last );
      it += -3;
      TEST_ASSERT( it == first );
   }

   void check_fields( const auto& source )
   {
      const auto slice = source.slice( 1, 3 );
      check_positions( slice );
      auto it = slice.begin();
      const auto first = *it;
      const auto saved = *source.slice( 1, 3 ).begin();
      ++it;
      TEST_ASSERT( first.template as< int >() == 2 );
      TEST_ASSERT( saved.template as< int >() == 2 );
      TEST_ASSERT( it->index() == 1 );
      TEST_ASSERT( it->template as< int >() == 3 );
      TEST_ASSERT( it[ -1 ].template as< int >() == 2 );
      TEST_ASSERT( it[ 1 ].template as< int >() == 4 );
      const auto reverse = source.slice( 1, 3 ).rbegin();
      TEST_ASSERT( reverse[ 2 ].template as< int >() == 2 );
      TEST_ASSERT( reverse->index() == 2 );
      TEST_ASSERT( reverse->template as< int >() == ( *reverse ).template as< int >() );
      TEST_ASSERT( ( reverse + 1 )->index() == 1 );
      TEST_ASSERT( ( reverse + 2 )->template as< int >() == 2 );
      TEST_ASSERT( ( *reverse ).template as< int >() == 4 );
      const auto found = std::ranges::find_if( source.slice( 1, 3 ), []( const auto& f ) { return f.index() == 1; } );
      TEST_ASSERT( found == it );
      TEST_ASSERT( found->template as< int >() == 3 );

      const auto reversed = source.slice( 1, 3 ) | std::views::reverse;
      TEST_ASSERT( reversed[ 0 ].template as< int >() == 4 );
      TEST_ASSERT( reversed[ 2 ].template as< int >() == 2 );
   }

   void run()
   {
      const auto c = pq::connection::create( pq::internal::test_database() );
      check_typed_views( *c );
      check_owning_views( *c );
      check_reference_identity( *c );
      check_lazy_conversion( *c );
      check_typed_copy( *c );
      check_copy_views( *c );
      const auto empty = c->execute( "SELECT 1 WHERE FALSE" );
      TEST_ASSERT( empty.rbegin() == empty.rend() );
      TEST_ASSERT( empty.begin() == empty.end() );
      TEST_ASSERT( std::ranges::distance( empty ) == 0 );

      const auto zero_columns = c->execute( "SELECT FROM generate_series(1, 3)" );
      TEST_ASSERT( zero_columns.columns() == 0 );
      TEST_ASSERT( zero_columns.size() == 3 );
      TEST_ASSERT( !zero_columns.empty() );
      check_positions( zero_columns );
      std::size_t count = 0;
      for( const auto row : zero_columns ) {
         TEST_ASSERT( row.begin() == row.end() );
         ++count;
      }
      TEST_ASSERT( count == 3 );
      for( auto it = zero_columns.rbegin(); it != zero_columns.rend(); ++it ) {
         TEST_ASSERT( it->rbegin() == it->rend() );
         --count;
      }
      TEST_ASSERT( count == 0 );
      TEST_ASSERT( zero_columns.at( 2 ).columns() == 0 );
      TEST_THROWS( zero_columns.at( 3 ) );
      TEST_THROWS( zero_columns.name( 0 ) );
      TEST_THROWS( zero_columns.index( "missing" ) );
      TEST_THROWS( zero_columns.get( 0, 0 ) );
      TEST_THROWS( zero_columns[ 0 ].at( 0 ) );
      TEST_THROWS( zero_columns[ 0 ].slice( 0, 1 ) );
      TEST_THROWS( zero_columns[ 0 ].slice( std::numeric_limits< std::size_t >::max(), 1 ) );
      TEST_THROWS( zero_columns.vector< int >() );

      const auto command = c->execute( "RESET application_name" );
      TEST_ASSERT( command.columns() == 0 );
      TEST_ASSERT( command.empty() );
      TEST_ASSERT( command.begin() == command.end() );
      TEST_ASSERT( command.rbegin() == command.rend() );
      TEST_THROWS( command.vector< int >() );
      TEST_THROWS( command.at( 0 ) );

      const auto rows = c->execute( "VALUES (1, 2, 3, 4), (5, 6, 7, 8), (9, 10, 11, 12)" );
      check_positions( rows );
      auto it = rows.begin();
      const auto first = *it;
      const auto saved = *rows.begin();
      const auto saved_iterator = it;
      ++it;
      TEST_ASSERT( saved_iterator->get< int >( 0 ) == 1 );
      TEST_ASSERT( first.get< int >( 0 ) == 1 );
      TEST_ASSERT( saved.get< int >( 0 ) == 1 );
      TEST_ASSERT( it->get< int >( 0 ) == 5 );
      TEST_ASSERT( it[ -1 ].get< int >( 0 ) == 1 );
      TEST_ASSERT( it[ 1 ].get< int >( 0 ) == 9 );
      const auto reverse = rows.rbegin();
      TEST_ASSERT( reverse[ 2 ].get< int >( 0 ) == 1 );
      TEST_ASSERT( reverse->get< int >( 0 ) == 9 );
      TEST_ASSERT( reverse->get< int >( 0 ) == ( *reverse ).get< int >( 0 ) );
      TEST_ASSERT( ( reverse + 1 )->get< int >( 0 ) == 5 );
      TEST_ASSERT( ( reverse + 2 )->get< int >( 0 ) == 1 );
      TEST_ASSERT( ( *reverse ).get< int >( 1 ) == 10 );
      check_fields( first );

      pq::table_reader reader( c->direct(), "COPY (VALUES (1, 2, 3, 4), (5, 6, 7, 8)) TO STDOUT" );
      auto current = reader.cend();
      auto copy = reader.cbegin();
      static_assert( noexcept( std::ranges::swap( current, copy ) ) );
      std::ranges::swap( current, copy );
      TEST_ASSERT( copy == reader.end() );
      TEST_ASSERT( current != reader.cend() );
      check_fields( *current );
      pq::table_row::const_iterator field;
      field = current->slice( 1, 3 ).slice( 1, 2 ).begin();
      TEST_ASSERT( field->as< int >() == 3 );
      TEST_ASSERT( field[ 1 ].as< int >() == 4 );
      current++;
      TEST_ASSERT( current->get< int >( 0 ) == 5 );
      TEST_ASSERT( ++current == reader.end() );
      TEST_ASSERT( current == pq::table_reader::const_iterator{} );

      pq::table_reader stream( c->direct(), "COPY (VALUES (1), (2), (3)) TO STDOUT" );
      int sum = 0;
      const auto consumed = std::ranges::for_each( stream, [ & ]( const pq::table_row& r ) { sum += r.as< int >(); } );
      TEST_ASSERT( consumed.in == stream.end() );
      TEST_ASSERT( sum == 6 );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
