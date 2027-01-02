// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include <tao/pq.hpp>

namespace
{
   static_assert( !std::is_default_constructible_v< tao::pq::field > );
   static_assert( std::is_trivially_copyable_v< tao::pq::field > );
   static_assert( !std::is_default_constructible_v< tao::pq::table_field > );
   static_assert( std::is_trivially_copyable_v< tao::pq::table_field > );

   void check_slice( const auto& row )
   {
      auto source = row.slice( 1, 3 );
      auto saved = source.at( 0 );
      auto it_saved = source.begin();
      source = row.slice( 0, 1 );
      TEST_ASSERT( saved.template as< int >() == 2 );
      TEST_ASSERT( it_saved->template as< int >() == 2 );

      auto other = row.slice( 1, 3 ).slice( 1, 2 )[ 1 ];
      static_assert( std::is_nothrow_swappable_v< decltype( saved ) > );
      static_assert( noexcept( std::ranges::swap( saved, other ) ) );
      std::ranges::swap( saved, other );
      TEST_ASSERT( saved.index() == 1 );
      TEST_ASSERT( saved.template as< int >() == 4 );
      TEST_ASSERT( other.index() == 0 );
      TEST_ASSERT( other.get() == std::string_view( "2" ) );

      const auto from_slice = row.slice( 2, 2 ).begin();
      TEST_ASSERT( !from_slice->template optional< int >() );
      TEST_ASSERT( from_slice[ 1 ].template as< int >() == 4 );

      auto slice = row.slice( 1, 3 );
      static_assert( std::is_nothrow_swappable_v< decltype( source ) > );
      static_assert( noexcept( std::ranges::swap( source, slice ) ) );
      std::ranges::swap( source, slice );
      TEST_ASSERT( source.columns() == 3 );
      TEST_ASSERT( source[ 0 ].template as< int >() == 2 );
      TEST_ASSERT( slice.columns() == 1 );
      TEST_ASSERT( slice[ 0 ].template as< int >() == 1 );
      std::ranges::swap( source, slice );
      TEST_ASSERT( slice.at( 0 ).get() == std::string_view( "2" ) );
      TEST_ASSERT( slice[ 0 ].template as< int >() == 2 );
      TEST_ASSERT( slice.at( 1 ).is_null() );
      TEST_ASSERT( !slice[ 1 ].template optional< int >() );
      TEST_ASSERT( slice.at( 2 ).index() == 2 );
      TEST_THROWS( slice.at( 3 ) );

      const auto nested = slice.slice( 1, 2 );
      constexpr auto max = std::numeric_limits< std::size_t >::max();
      TEST_THROWS( nested.slice( max, 1 ) );
      TEST_THROWS( nested.slice( 1, max ) );
      TEST_THROWS( nested.at( max ) );
      // The next column exists in the underlying row, but lies outside this slice.
      const auto outside = nested.slice( 0, 1 )[ 1 ];
      TEST_ASSERT( outside.index() == 1 );
      try {
         std::ignore = outside.template optional< int >();
         TEST_FAILED;
      }
      catch( const std::out_of_range& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "column 1 out of range [0, 1)" );
      }

      auto it = nested.begin();
      TEST_ASSERT( it->index() == 0 );
      TEST_ASSERT( it->is_null() );
      ++it;
      TEST_ASSERT( it->index() == 1 );
      TEST_ASSERT( it->template as< int >() == 4 );
      TEST_ASSERT( nested[ 1 ].template as< int >() == 4 );
      ++it;
      TEST_ASSERT( it == nested.end() );
   }

   void check_exact_names( tao::pq::connection& connection )
   {
      using tao::pq::exact_name;
      using tao::pq::internal::expect;

      const auto result = connection.execute( R"(SELECT 1 AS a, 2 AS "A", 3 AS "a""b", 4 AS "A")" );
      const auto row = result.at( 0 );
      const exact_name upper( result.name( 1 ) );
      TEST_ASSERT( result.index( "A" ) == 0 );
      TEST_ASSERT( result.index( upper ) == 1 );
      TEST_ASSERT( row[ upper ].as< int >() == 2 );
      TEST_ASSERT( !row.find_column( exact_name( "\"A\"" ) ) );

      std::string source = "a\"b!";
      const exact_name quoted( std::string_view( source ).substr( 0, 3 ) );
      source[ 0 ] = 'x';
      TEST_ASSERT( row.at( quoted ).as< int >() == 3 );

      const auto slice = row.slice( 2, 2 );
      TEST_ASSERT( slice.find_column( upper ) == 1 );
      TEST_ASSERT( slice[ upper ].as< int >() == 4 );
      TEST_ASSERT( slice.index( "\"A\"" ) == 1 );
      const exact_name lower( "a" );
      TEST_ASSERT( !slice.find_column( lower ) );
      expect< std::out_of_range >( [ & ] { return slice.index( lower ); } );
      expect< std::out_of_range >( [ & ] { return slice.at( lower ); } );
      expect< std::out_of_range >( [ & ] { return slice[ lower ]; } );
   }

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::test_database() );
      check_exact_names( *connection );

      {
         const auto result = connection->execute( "SELECT i AS a, i + 1 AS b, NULL AS c, 4 AS d FROM generate_series(1, 2) i ORDER BY i" );
         check_slice( result[ 0 ] );
         auto it = result.begin();
         const auto first = ( *it )[ 1 ];
         ++it;
         const auto second = it->at( "b" );
         TEST_ASSERT( first.as< int >() == 2 );
         TEST_ASSERT( second.as< int >() == 3 );
         const auto named = result[ 0 ][ "b" ];
         TEST_ASSERT( named.name() == "b" );
         TEST_ASSERT( named.as< int >() == 2 );
         const auto retained = result[ 1 ].slice( 1, 3 ).slice( 1, 2 ).at( "d" );
         TEST_ASSERT( ( retained.index() == 1 ) && ( retained.name() == "d" ) );
         TEST_ASSERT( ( retained.type() == result.type( 3 ) ) && ( retained.view() == "4" ) );
         const auto slice = result[ 0 ].slice( 1, 2 );
         TEST_ASSERT( slice.at( 0 ).name() == "b" );
         TEST_ASSERT( slice.at( "b" ).as< int >() == 2 );
         TEST_ASSERT( slice.find_column( "c" ) == 1 );
         TEST_ASSERT( slice[ "c" ].is_null() );
         TEST_ASSERT( slice.optional< int >( 0 ) == 2 );
         TEST_ASSERT( !slice.optional< int >( 1 ) );
         TEST_THROWS( slice.optional< int >( 2 ) );
         try {
            std::ignore = slice.get< int >( 1 );
            TEST_FAILED;
         }
         catch( const tao::pq::conversion_error& e ) {
            TEST_ASSERT( ( e.diagnostics.row == 0 ) && ( e.diagnostics.column == 2 ) );
            TEST_ASSERT( e.diagnostics.column_name == "c" );
            TEST_ASSERT( std::string_view( e.what() ).contains( "unexpected NULL value" ) );
         }
         TEST_THROWS( slice.at( "d" ) );
         TEST_THROWS( slice.name( 2 ) );
      }
      {
         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT 1, 2, NULL, 4) TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         check_slice( reader.row() );
         const auto field = reader.row()[ 1 ];
         TEST_ASSERT( field.as< int >() == 2 );
      }

      const auto numbers = connection->execute( "SELECT 42" );
      TEST_ASSERT( numbers[ 0 ].as< int >() == 42 );
      const auto squares = connection->execute( "SELECT 1764" );
      TEST_ASSERT( squares.at( 0 ).optional< int >() == 1764 );
      const auto nulls = connection->execute( "SELECT NULL" );
      TEST_ASSERT( !nulls[ 0 ].as< std::optional< int > >() );

      TEST_ASSERT( numbers[ 0 ][ 0 ].get() == std::string( "42" ) );
      TEST_ASSERT( numbers[ 0 ][ 0 ].as< int >() == 42 );
      TEST_ASSERT( numbers[ 0 ][ 0 ].optional< int >() == 42 );

      const auto pairs = connection->execute( "SELECT 1, 2" );
      TEST_ASSERT( pairs[ 0 ].as< std::pair< int, int > >() == std::pair< int, int >( 1, 2 ) );
      const auto tuples = connection->execute( "SELECT 1, 2, 3, 4" );
      TEST_ASSERT( tuples[ 0 ].as< std::tuple< int, int, int, int > >() == std::tuple< int, int, int, int >( 1, 2, 3, 4 ) );

      TEST_THROWS( numbers[ 0 ].as< bool >() );

      const auto result = connection->execute( "SELECT 1 AS a, 2 AS B, 3 AS \"C\", 4 as \"A\"" );
      const auto row = result[ 0 ];

      TEST_ASSERT( row.columns() == 4 );

      TEST_ASSERT( row.name( 0 ) == "a" );
      TEST_ASSERT( row.name( 1 ) == "b" );
      TEST_ASSERT( row.name( 2 ) == "C" );
      TEST_ASSERT( row.name( 3 ) == "A" );
      TEST_THROWS( row.name( 4 ) );

      TEST_ASSERT( row.at( 0 ).name() == "a" );
      TEST_ASSERT( row[ 1 ].name() == "b" );
      TEST_ASSERT( row.at( 2 ).name() == "C" );
      TEST_ASSERT( row[ 3 ].name() == "A" );
      TEST_THROWS( row.at( 4 ) );

      TEST_ASSERT( row.index( "a" ) == 0 );
      TEST_ASSERT( row.index( "A" ) == 0 );
      TEST_ASSERT( row.index( "\"a\"" ) == 0 );
      TEST_ASSERT( row.index( "\"A\"" ) == 3 );

      TEST_ASSERT( row.index( "b" ) == 1 );
      TEST_ASSERT( row.index( "B" ) == 1 );
      TEST_ASSERT( row.index( "\"b\"" ) == 1 );
      TEST_THROWS( row.index( "\"B\"" ) );

      TEST_THROWS( row.index( "c" ) );
      TEST_THROWS( row.index( "C" ) );
      TEST_THROWS( row.index( "\"c\"" ) );
      TEST_ASSERT( row.index( "\"C\"" ) == 2 );

      TEST_THROWS( row.get< std::string >( 4 ) );
      TEST_THROWS( row.get< std::optional< std::string > >( 4 ) );
      TEST_THROWS( row.get< std::pair< std::string, std::string > >( 3 ) );

      const auto result2 = connection->execute( "SELECT 1 AS a, 2 AS b, 3 AS a" );
      const auto row2 = result2[ 0 ];

      TEST_ASSERT( result2.find_column( "a" ) == 0 );
      TEST_ASSERT( row2.find_column( "a" ) == 0 );
      TEST_ASSERT( row2.slice( 1, 2 ).find_column( "A" ) == 1 );
      TEST_ASSERT( !row2.slice( 1, 1 ).find_column( "a" ) );
      TEST_ASSERT( !row2.slice( 0, 1 ).find_column( "b" ) );
      TEST_ASSERT( !row2.find_column( "missing" ) );

      TEST_ASSERT( row2.index( "a" ) == 0 );
      TEST_ASSERT( row2.index( "A" ) == 0 );
      TEST_ASSERT( row2.slice( 1, 2 ).index( "a" ) == 1 );
      TEST_ASSERT( row2.slice( 1, 2 ).index( "A" ) == 1 );

      TEST_THROWS( row2.slice( 1, 1 ).index( "a" ) );
      TEST_THROWS( row2.slice( 1, 1 ).index( "A" ) );
      TEST_THROWS( row2.slice( 2, 1 ).index( "b" ) );
      TEST_THROWS( row2.slice( 2, 1 ).index( "B" ) );

      TEST_THROWS( row2.slice( 0, 0 ) );
      TEST_THROWS( row2.slice( 1, 0 ) );
      TEST_THROWS( row2.slice( 2, 0 ) );

      TEST_THROWS( row2.slice( 0, 4 ) );
      TEST_THROWS( row2.slice( 1, 3 ) );
      TEST_THROWS( row2.slice( 2, 2 ) );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
