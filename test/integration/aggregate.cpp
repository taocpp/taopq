// Copyright (c) 2020-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/result_traits.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <cstddef>
#include <deque>
#include <list>
#include <memory_resource>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

namespace example
{
   struct user_id
   {
      int value;

      auto operator==( const user_id& ) const -> bool = default;
   };

   struct account
   {
      int id;

      static auto from_taopq( const user_id& input ) -> account
      {
         return { input.value };
      }
   };

   struct score
   {
      int value;

      static auto from_taopq( std::optional< int > input ) noexcept -> score
      {
         return { input.value_or( -1 ) };
      }
   };

   struct bound_score
   {
      int value;
   };

   struct field_value
   {
      int value;
   };

   struct nullable_field
   {
      int value;
   };

   template< typename T >
   struct wrapped_field
   {
      int value;

      static auto from_taopq( const T input ) noexcept -> wrapped_field
      {
         return { input.value };
      }
   };

   struct row_value
   {
      int value;
   };

   struct row_sum
   {
      int value;
   };

   struct allocated_int
   {
      using allocator_type = std::pmr::polymorphic_allocator< allocated_int >;

      int value;

      explicit allocated_int( const int v ) noexcept
         : value( v )
      {}

      allocated_int( const allocated_int& ) = delete;
      allocated_int( allocated_int&& ) = delete;

      allocated_int( allocated_int&& other, const allocator_type& /*unused*/ ) noexcept
         : value( other.value )
      {}

      static auto from_taopq( const int v ) noexcept -> allocated_int
      {
         return allocated_int( v );
      }
   };

   // Consume each prvalue directly, without storing or moving it.
   struct sum
   {
      using value_type = allocated_int;

      int total = 0;
      std::size_t reserved = 0;

      void reserve( const std::size_t rows )
      {
         TEST_ASSERT( total == 0 );
         reserved = rows;
      }

      auto end() const noexcept -> int
      {
         return total;
      }

      void insert( const int hint, const value_type item )
      {
         TEST_ASSERT( hint == total );
         total += item.value;
      }

      void push_back( const value_type item )
      {
         total += item.value;
      }
   };

   struct named_value
   {
      std::string name;
      int value;
   };

   template< typename T, typename Id = int >
   struct entry
   {
      const Id id;
      T name;
   };

   struct label
   {
      std::string text;

      static auto from_taopq( const int id, const std::string& name ) -> label
      {
         return { std::to_string( id ) + " " + name };
      }
   };

   struct user
   {
      std::string name;
      int age;
      std::string planet;
   };

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user_id > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::sum > = true;

template<>
struct tao::pq::bind< example::bound_score >
{
   static auto from_taopq( const std::optional< int >& input ) -> example::bound_score
   {
      return { input.value_or( -2 ) };
   }
};

template<>
struct tao::pq::result_traits< example::named_value >
{
   static constexpr bool self_contained = true;

   static auto from( const row& input ) -> example::named_value
   {
      return { input.name( 0 ), input.as< int >() };
   }
};

template<>
struct tao::pq::result_traits< example::field_value >
{
   static constexpr bool self_contained = true;

   static auto from( const char*& text ) -> example::field_value
   {
      return { result_traits< int >::from( text ) };
   }

   // Passing get() directly would silently select this overload.
   static auto from( const char*&& ) -> example::field_value
   {
      return { -1 };
   }
};

template<>
struct tao::pq::result_traits< example::nullable_field >
{
   static constexpr bool self_contained = true;

   static auto from( const char* text ) -> example::nullable_field
   {
      return { result_traits< int >::from( text ) };
   }

   static auto null() -> example::nullable_field
   {
      return { -3 };
   }
};

template<>
struct tao::pq::result_traits< example::row_value >
{
   static constexpr bool self_contained = true;

   template< typename Row >
      requires( std::same_as< Row, row > || std::same_as< Row, table_row > )
   static auto from( const Row& input ) -> example::row_value
   {
      return { input.template as< int >() };
   }

   static auto from( row& ) -> example::row_value = delete;
   static auto from( row&& ) -> example::row_value = delete;
   static auto from( table_row& ) -> example::row_value = delete;
   static auto from( table_row&& ) -> example::row_value = delete;
};

template<>
struct tao::pq::result_traits< example::row_sum >
{
   static constexpr std::size_t size = 2;
   static constexpr bool self_contained = true;

   template< typename Row >
      requires( std::same_as< Row, row > || std::same_as< Row, table_row > )
   static auto from( const Row& input ) -> example::row_sum
   {
      const auto [ first, second ] = input.template pair< int, std::optional< int > >();
      return { first + second.value_or( 0 ) };
   }

   // A temporary slice would silently select a different conversion.
   static auto from( row&& ) -> example::row_sum
   {
      return { -1 };
   }

   static auto from( table_row&& ) -> example::row_sum
   {
      return { -1 };
   }
};

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

template< typename T, typename Id >
inline constexpr bool tao::pq::is_aggregate< example::entry< T, Id > > = true;

namespace
{
   using namespace tao::pq::test;
   using enum conversion;
   using enum lifetime;

   static_assert( check_result< example::account, composite, self_contained >() );
   static_assert( check_result< example::score, nullable_direct, self_contained >() );
   static_assert( check_result< example::bound_score, nullable_direct, self_contained >() );

   static_assert( check_result< example::user, composite, self_contained, 3 >() );
   static_assert( check_result< example::entry< std::string_view >, composite, borrowed, 2 >() );
   static_assert( check_result< example::entry< example::named_value >, query_only, self_contained, 2 >() );
   static_assert( check_as< const tao::pq::table_row&, example::entry< const std::string& >, false >() );

   static_assert( !std::convertible_to< tao::pq::row, example::user > );
   static_assert( !std::convertible_to< tao::pq::table_row, example::user > );
   static_assert( !std::convertible_to< tao::pq::table_field, example::user_id > );
   static_assert( !std::convertible_to< tao::pq::table_row, example::row_value > );

   using details = std::pair< example::user_id, std::optional< int > >;
   using optional_details = std::optional< details >;
   using record = std::tuple< int, optional_details, int >;

   struct details_view
   {
      optional_details data;
      std::string_view tail;

      static auto from_taopq( optional_details&& data, const std::string_view tail ) -> details_view
      {
         return { std::move( data ), tail };
      }
   };

   // A custom collection needs neither reserve() nor a range interface.
   struct totals
   {
      using value_type = std::pair< example::row_value, std::optional< example::row_value > >;

      int sum = 0;

      [[nodiscard]] auto end() const noexcept -> int
      {
         return sum;
      }

      void insert( const int position, const value_type& item )
      {
         TEST_ASSERT( position == sum );
         sum += item.first.value;
         if( item.second ) {
            sum += item.second->value;
         }
      }

      void push_back( const value_type& )
      {
         TEST_FAILED;  // Custom containers still use insert(), even when both operations exist.
      }
   };

   void check_collections( tao::pq::connection& connection )
   {
      const std::string sql = "SELECT * FROM (VALUES (1, NULL::int), (2, 39)) AS t(id, extra) ORDER BY id";
      const auto result = connection.execute( sql );
      const auto names = result.vector< std::pair< int, std::optional< example::named_value > > >();
      TEST_ASSERT( ( names.size() == 2 ) && !names.front().second );
      const auto& extra = names.back().second;
      TEST_ASSERT( extra && ( extra->name == "extra" ) && ( extra->value == 39 ) );
      TEST_ASSERT( result.as_container< totals >().sum == 42 );
      tao::pq::table_reader reader( connection.direct(), "COPY (" + sql + ") TO STDOUT" );
      TEST_ASSERT( reader.as_container< totals >().sum == 42 );
   }

   void check_immovable_elements( tao::pq::connection& connection )
   {
      using value = example::allocated_int;
      using values = std::pmr::vector< value >;
      static_assert( !std::is_move_constructible_v< value > );
      static_assert( !tao::pq::result_type< std::vector< value > > );
      static_assert( check_result< values, direct, self_contained >() );
      static_assert( check_result< example::sum, direct, self_contained >() );
      const auto check = []( const values& v ) {
         TEST_ASSERT( ( v.size() == 2 ) && ( v[ 0 ].value == 13 ) && ( v[ 1 ].value == 29 ) );
      };

      const std::string sql = "VALUES (13), (29) ORDER BY 1";
      const auto rows = connection.execute( sql );
      const auto copy = [ & ] { return tao::pq::table_reader( connection.direct(), "COPY (" + sql + ") TO STDOUT" ); };
      const auto collected = rows.as_container< example::sum >();
      TEST_ASSERT( ( collected.reserved == rows.size() ) && ( collected.total == 42 ) );
      TEST_ASSERT( copy().as_container< example::sum >().total == 42 );
      check( rows.vector< value, value::allocator_type >() );
      check( copy().vector< value, value::allocator_type >() );

      const auto array = connection.execute( "SELECT ARRAY[13, 29]" );
      TEST_ASSERT( array.as< example::sum >().total == 42 );
      check( array.as< values >() );
   }

   void check_nonassignable_elements( tao::pq::connection& connection )
   {
      using entry = example::entry< std::string >;
      using pair = std::pair< const int, std::string >;
      static_assert( !std::is_move_assignable_v< entry > && !std::is_move_assignable_v< pair > );

      const std::string sql = "VALUES (2, 'two'), (1, 'one'), (2, 'two') ORDER BY 1";
      const auto result = connection.execute( sql );
      const auto copy = [ & ] { return tao::pq::table_reader( connection.direct(), "COPY (" + sql + ") TO STDOUT" ); };
      const auto check_entries = []( const auto& entries ) {
         TEST_ASSERT( entries.size() == 3 );
         TEST_ASSERT( ( entries[ 0 ].id == 1 ) && ( entries[ 0 ].name == "one" ) );
         TEST_ASSERT( ( entries[ 1 ].id == 2 ) && ( entries[ 1 ].name == "two" ) );
         TEST_ASSERT( ( entries[ 2 ].id == 2 ) && ( entries[ 2 ].name == "two" ) );
      };
      check_entries( result.vector< entry >() );
      check_entries( copy().vector< entry >() );
      check_entries( result.as_container< std::deque< entry > >() );
      check_entries( copy().as_container< std::deque< entry > >() );

      const std::vector< pair > expected{ { 1, "one" }, { 2, "two" }, { 2, "two" } };
      TEST_ASSERT( result.as_container< std::vector< pair > >() == expected );
      TEST_ASSERT( copy().as_container< std::vector< pair > >() == expected );

      const auto empty = connection.execute( "SELECT 1, 'one' WHERE FALSE" );
      TEST_ASSERT( empty.as_container< std::pmr::vector< entry > >().empty() );
      tao::pq::table_reader reader( connection.direct(), "COPY (SELECT 1, 'one' WHERE FALSE) TO STDOUT" );
      TEST_ASSERT( reader.as_container< std::pmr::deque< entry > >().empty() );
   }

   // Start at column 1, skip both columns of the optional even when it is
   // disengaged, and borrow the final column from the original row.
   template< typename T >
   void check_nested( const auto& row, const optional_details& expected )
   {
      static_assert( check_result< T, composite, borrowed, 3 >() );
      const auto [ data, tail ] = row.template get< T >( 1 );
      TEST_ASSERT( data == expected );
      TEST_ASSERT( ( tail == "99" ) && ( tail.data() == row.get( 3 ) ) );
   }

   void check_row( const auto& row )
   {
      // Only the two middle columns belong to the optional.
      const auto [ first, data, last ] = row.template as< record >();
      TEST_ASSERT( last == 99 );
      TEST_ASSERT( data.has_value() == ( first != 1 ) );
      check_nested< std::pair< optional_details, std::string_view > >( row, data );
      check_nested< std::tuple< optional_details, std::string_view > >( row, data );
      check_nested< example::entry< std::string_view, optional_details > >( row, data );
      check_nested< details_view >( row, data );
      TEST_ASSERT( row.template optional< details >( 1 ).has_value() == data.has_value() );
      const auto sum = row.template optional< example::row_sum >( 1 );
      TEST_ASSERT( sum.has_value() == data.has_value() );
      const auto field = row[ 1 ].template optional< example::field_value >();
      TEST_ASSERT( field.has_value() == data.has_value() );
      TEST_ASSERT( row[ 1 ].template optional< example::user_id >().has_value() == data.has_value() );
      TEST_ASSERT( row[ 1 ].template optional< example::row_value >().has_value() == data.has_value() );
      TEST_ASSERT( row[ 1 ].template as< example::score >().value == ( data ? 42 : -1 ) );
      TEST_ASSERT( row[ 1 ].template as< example::bound_score >().value == ( data ? 42 : -2 ) );
      using nullable = example::nullable_field;
      const auto expected = data ? 42 : -3;
      TEST_ASSERT( row[ 1 ].template as< nullable >().value == expected );
      TEST_ASSERT( std::get< 0 >( row[ 1 ].template as< std::tuple< nullable > >() ).value == expected );
      TEST_ASSERT( row[ 1 ].template as< example::wrapped_field< nullable > >().value == expected );
      TEST_ASSERT( row[ 1 ].template optional< nullable >().has_value() == data.has_value() );
      if( data ) {
         TEST_ASSERT( data->first.value == 42 );
         // Aggregate initialization can consume an immovable result directly.
         const auto item = row.template get< example::entry< example::allocated_int > >( 0 );
         TEST_ASSERT( ( item.id == first ) && ( item.name.value == 42 ) );
         TEST_ASSERT( field->value == 42 );
         TEST_ASSERT( row[ 1 ].template as< example::field_value >().value == 42 );
         TEST_ASSERT( std::get< 0 >( row[ 1 ].template as< std::tuple< example::field_value > >() ).value == 42 );
         TEST_ASSERT( row[ 1 ].template as< example::wrapped_field< example::field_value > >().value == 42 );
         TEST_ASSERT( data->second == ( ( first == 2 ) ? std::nullopt : std::optional( 7 ) ) );
         TEST_ASSERT( sum->value == ( ( first == 2 ) ? 42 : 49 ) );
         TEST_ASSERT( row.template get< example::row_sum >( 1 ).value == sum->value );
         const auto [ entry, tail ] = row.template tuple< example::entry< example::row_sum >, int >();
         TEST_ASSERT( ( entry.id == first ) && ( entry.name.value == sum->value ) && ( tail == last ) );
         TEST_ASSERT( row[ 1 ].template as< example::account >().id == 42 );
         TEST_ASSERT( row[ 1 ].template as< example::row_value >().value == 42 );
         TEST_ASSERT( std::get< 0 >( row[ 1 ].template as< std::tuple< example::user_id > >() ).value == 42 );
         const auto [ wrapped ] = row.slice( 1, 2 ).template tuple< details >();
         TEST_ASSERT( ( wrapped.first.value == 42 ) && ( wrapped.second == data->second ) );
      }
   }

   void check_composites( tao::pq::connection& connection )
   {
      const std::string sql = "SELECT * FROM (VALUES (1, NULL, NULL, 99), (2, 42, NULL, 99), (3, 42, 7, 99)) AS t ORDER BY 1";
      const auto result = connection.execute( sql );
      for( const auto row : result ) {
         check_row( row );
      }
      const auto values = result.iter< int, optional_details, int >();
      TEST_ASSERT( values.size() == 3 );
      TEST_ASSERT( !std::get< 1 >( values[ 0 ] ) );
      TEST_ASSERT( std::get< 1 >( values[ 1 ] ) == details{ { 42 }, std::nullopt } );
      TEST_ASSERT( std::get< 1 >( values[ 2 ] ) == details{ { 42 }, 7 } );

      tao::pq::table_reader reader( connection.direct(), "COPY (" + sql + ") TO STDOUT" );
      for( const auto row : reader ) {
         check_row( row );
      }
      const auto rows = tao::pq::table_reader( connection.direct(), "COPY (" + sql + ") TO STDOUT" ).vector< record >();
      TEST_ASSERT( ( rows.size() == 3 ) && !std::get< 1 >( rows.front() ) );
      TEST_ASSERT( std::get< 1 >( rows.back() ) == details{ { 42 }, 7 } );

      const auto missing = connection.execute( "SELECT NULL::int" );
      TEST_ASSERT( !missing.as< std::optional< example::user_id > >() );
      const auto score = missing.optional< example::score >();
      TEST_ASSERT( score && ( score->value == -1 ) );
      TEST_ASSERT( !missing.as< std::optional< example::score > >() );
      TEST_ASSERT( !connection.execute( "SELECT 1 WHERE FALSE" ).optional< example::score >() );
      const auto field = missing.optional< example::nullable_field >();
      TEST_ASSERT( field && ( field->value == -3 ) );
      TEST_ASSERT( !missing.as< std::optional< example::nullable_field > >() );
      const auto array = connection.execute( "SELECT ARRAY[NULL, 4]" );
      const auto scores = array.as< std::vector< example::score > >();
      TEST_ASSERT( ( scores.size() == 2 ) && ( scores[ 0 ].value == -1 ) && ( scores[ 1 ].value == 4 ) );
      const auto fields = array.as< std::vector< example::nullable_field > >();
      TEST_ASSERT( ( fields.size() == 2 ) && ( fields[ 0 ].value == -3 ) && ( fields[ 1 ].value == 4 ) );
      const auto tuples = array.as< std::vector< std::tuple< example::nullable_field > > >();
      TEST_ASSERT( ( tuples.size() == fields.size() ) && ( std::get< 0 >( tuples[ 0 ] ).value == fields[ 0 ].value ) );

      const auto pair = connection.execute( "SELECT $1::int, $2::int", std::tuple< details >{ details{ { 42 }, 7 } } );
      TEST_ASSERT( std::get< 0 >( pair.tuple< details >() ).first.value == 42 );
      TEST_ASSERT( connection.execute( "SELECT $1::int", std::tuple{ 42 } ).as< example::account >().id == 42 );
      try {
         std::ignore = connection.execute( "SELECT NULL::int, 7" ).as< optional_details >();
      }
      catch( const tao::pq::conversion_error& ) {
         return;
      }
      TEST_FAILED;
   }

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::test_database() );
      check_collections( *connection );
      check_immovable_elements( *connection );
      check_nonassignable_elements( *connection );
      check_composites( *connection );

      {
         const int id = 42;
         const std::string name = "Aurora";
         const example::entry< const std::string& > input{ id, name };
         const auto output = connection->execute( "SELECT $1::int, $2::text", input ).as< example::entry< const std::string > >();
         TEST_ASSERT( output.id == id );
         TEST_ASSERT( output.name == name );

         const auto result = connection->execute( "SELECT $1::int, $2::text", std::tie( id, name ) );
         const auto view = result.as< example::entry< std::string_view > >();
         TEST_ASSERT( view.name == name );
         TEST_ASSERT( view.name.data() == result.get( 0, 1 ) );
         TEST_ASSERT( result.map< int, std::string >().at( id ) == name );
         TEST_ASSERT( result.as< example::label >().text == "42 Aurora" );

         using entries = std::list< example::entry< std::string > >;
         const auto rows = tao::pq::table_reader( connection->direct(), "COPY (SELECT 42, 'Aurora') TO STDOUT" ).as_container< entries >();
         TEST_ASSERT( rows.size() == 1 );
         TEST_ASSERT( rows.front().id == id );
         TEST_ASSERT( rows.front().name == name );

         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT 42, 'Aurora') TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         const auto borrowed = reader.row().as< example::entry< std::string_view > >();
         TEST_ASSERT( ( borrowed.id == id ) && ( borrowed.name == name ) );
         TEST_ASSERT( borrowed.name.data() == reader.row().get( 1 ) );
         try {
            (void)reader.row().as< example::user >();
            TEST_FAILED;
         }
         catch( const tao::pq::result_error& ) {
            const auto first = reader.row().slice( 0, 1 ).as< example::user_id >();
            TEST_ASSERT( first.value == id );
         }
         TEST_ASSERT( !reader.get_row() );
      }

      connection->execute( "DROP TABLE IF EXISTS tao_aggregate_test" );
      connection->execute( "CREATE TABLE tao_aggregate_test ( name TEXT PRIMARY KEY, age INTEGER, planet TEXT )" );

      {
         const example::user u{
            .name = "R. Giskard Reventlov",
            .age = 42,
            .planet = "Aurora"
         };
         TEST_EXECUTE( connection->execute( "INSERT INTO tao_aggregate_test VALUES ( $1, $2, $3 )", u ) );
      }

      for( const auto u : connection->execute( "SELECT name, age, planet FROM tao_aggregate_test" ).iter< example::user >() ) {
         TEST_ASSERT( u.name == "R. Giskard Reventlov" );
         TEST_ASSERT( u.age == 42 );
         TEST_ASSERT( u.planet == "Aurora" );
      }

      tao::pq::table_reader reader( connection->direct(), "COPY tao_aggregate_test TO STDOUT" );
      std::vector< example::user > users;
      for( const auto u : reader.iter< example::user >() ) {
         users.push_back( u );
      }
      TEST_ASSERT( users.size() == 1 );
      TEST_ASSERT( ( users.front().name == "R. Giskard Reventlov" ) && ( users.front().age == 42 ) && ( users.front().planet == "Aurora" ) );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
