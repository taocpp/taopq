// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

struct box_text
{
   std::string text;

   [[nodiscard]] auto to_taopq() const -> std::string
   {
      return text;
   }

   [[nodiscard]] static auto from_taopq( std::string value ) -> box_text
   {
      return { std::move( value ) };
   }

   auto operator==( const box_text& ) const -> bool = default;
};

template<>
inline constexpr char tao::pq::array_delimiter< box_text > = ';';

using byte_buffer = std::vector< unsigned char >;

template<>
inline constexpr bool tao::pq::is_array< byte_buffer > = false;

template<>
struct tao::pq::bind< byte_buffer >
{
   [[nodiscard]] static auto to_taopq( const byte_buffer& value ) -> tao::pq::binary_view
   {
      return tao::pq::to_binary_view( value );
   }

   [[nodiscard]] static auto from_taopq( const tao::pq::binary& value ) -> byte_buffer
   {
      byte_buffer result( value.size() );
      std::ranges::transform( value, result.begin(), []( const std::byte b ) { return std::to_integer< unsigned char >( b ); } );
      return result;
   }
};

// Opt into an SQL array of numbers for this fixed-size byte buffer.
template<>
inline constexpr bool tao::pq::is_array_parameter< std::array< std::byte, 3 > > = true;

template<>
struct tao::pq::bind< std::byte >
{
   [[nodiscard]] static auto to_taopq( const std::byte value ) -> int
   {
      return std::to_integer< int >( value );
   }
};

namespace
{
   void check_scalar_buffers( tao::pq::connection& c )
   {
      namespace pq = tao::pq;
      static_assert( !pq::is_array_parameter< byte_buffer > && !pq::is_array_result< byte_buffer > );
      const byte_buffer data{ 0, 255 };
      using batch = std::vector< byte_buffer >;
      const batch values{ data, {} };
      const auto rows = c.execute( "SELECT $1, $2, $3, $4::int[]", data, values, pq::as_array( values ), pq::as_array( data ) );
      TEST_ASSERT( rows.type( 0 ) == pq::oid::bytea );
      TEST_ASSERT( rows[ 0 ].get< byte_buffer >( 0 ) == data );
      TEST_ASSERT( ( rows.type( 1 ) == pq::oid::bytea_array ) && ( rows.type( 2 ) == pq::oid::bytea_array ) );
      TEST_ASSERT( rows[ 0 ].get< batch >( 1 ) == values );
      TEST_ASSERT( rows[ 0 ].get< batch >( 2 ) == values );
      TEST_ASSERT( rows[ 0 ].get< std::vector< int > >( 3 ) == std::vector< int >{ 0, 255 } );

      using matrix = std::vector< batch >;
      const matrix nested{ values, values };
      const pq::parameter bound( nested );
      const auto result = c.execute( "SELECT $1, array_ndims($1)", bound );
      TEST_ASSERT( result.type( 0 ) == pq::oid::bytea_array );
      TEST_ASSERT( result[ 0 ].get< matrix >( 0 ) == nested );
      TEST_ASSERT( result[ 0 ].get< int >( 1 ) == 2 );
   }

   void check_byte_arrays( tao::pq::connection& c )
   {
      namespace pq = tao::pq;
      constexpr std::array bytes{ std::byte{ 0 }, std::byte{ 255 } };
      const pq::binary expected{ bytes.begin(), bytes.end() };
      const pq::parameter bound( std::array{ bytes, bytes }, std::array< std::byte, 0 >{} );
      const auto rows = c.execute( "SELECT $1, $2, $3", bytes, bound );
      TEST_ASSERT( rows.type( 0 ) == pq::oid::bytea );
      TEST_ASSERT( rows[ 0 ].get< pq::binary >( 0 ) == expected );
      TEST_ASSERT( rows.type( 1 ) == pq::oid::bytea_array );
      TEST_ASSERT( rows[ 0 ].get< std::vector< pq::binary > >( 1 ) == std::vector{ expected, expected } );
      TEST_ASSERT( rows[ 0 ].get< pq::binary >( 2 ).empty() );

      c.execute( "CREATE TEMP TABLE tags (tag bytea)" );
      pq::table_writer writer( c.direct(), "COPY tags FROM STDIN" );
      writer.insert( bytes );
      TEST_ASSERT( writer.finish() == 1 );
      TEST_ASSERT( c.execute( "SELECT tag FROM tags" ).as< pq::binary >() == expected );

      constexpr std::array rgb{ std::byte{ 0 }, std::byte{ 128 }, std::byte{ 255 } };
      TEST_ASSERT( c.execute( "SELECT $1::int[]", rgb ).as< std::vector< int > >() == std::vector{ 0, 128, 255 } );
      const std::array< unsigned char, 2 > numbers{ 0, 255 };
      TEST_ASSERT( c.execute( "SELECT $1::int[]", numbers ).as< std::vector< int > >() == std::vector{ 0, 255 } );
   }

   void check_array_ranges( tao::pq::connection& c )
   {
      namespace pq = tao::pq;
      using ids = std::vector< int >;
      const auto selected = [] {
         ids values{ 1, 2, 3, 4 };
         auto even = values | std::views::filter( []( const int n ) { return ( n % 2 ) == 0; } );
         return pq::as_array( even );
      }();
      const auto prepared = c.prepare( "range_array", "SELECT $1::int[]" );
      TEST_ASSERT( c.execute( prepared, selected ).as< ids >() == ids{ 2, 4 } );
      const auto rows = c.execute( "VALUES (2), (4) ORDER BY 1" );
      TEST_ASSERT( c.execute( "SELECT $1::int[] = $2::int[]", selected, pq::as_array( rows.iter< int >() ) ).as< bool >() );

      using id = pq::oid;
      const auto empty = pq::as_array( std::views::empty< id > );
      const auto nulls = pq::as_array( std::array< std::optional< id >, 2 >{} );
      const std::optional< decltype( pq::as_array( std::views::empty< id > ) ) > missing;
      const pq::parameter bound( std::tie( empty, nulls ), missing );
      const auto typed = c.execute( "SELECT $1, $2, $3", bound );
      TEST_ASSERT( ( typed.type( 0 ) == id::oid_array ) && ( typed.type( 1 ) == id::oid_array ) && ( typed.type( 2 ) == id::oid_array ) );
      TEST_ASSERT( typed[ 0 ].get< std::vector< id > >( 0 ).empty() );
      TEST_ASSERT( typed[ 0 ].get< std::vector< std::optional< id > > >( 1 ) == std::vector< std::optional< id > >( 2 ) );
      TEST_ASSERT( typed.is_null( 0, 2 ) );

      // Each text view expires on the next read. Serialize it before advancing.
      pq::table_reader reader( c.direct(), "COPY (VALUES ('a,b'), ('NULL'), ('a\"b'), ('c\\d')) TO STDOUT" );
      const auto names = pq::as_array( reader.iter< std::string_view >() );
      const std::vector< std::string > expected{ "a,b", "NULL", "a\"b", "c\\d" };
      TEST_ASSERT( c.execute( "SELECT $1::text[]", names ).as< std::vector< std::string > >() == expected );
      c.execute( "CREATE TEMP TABLE range_arrays (names text[])" );
      pq::table_writer writer( c.direct(), "COPY range_arrays FROM STDIN" );
      writer.insert( names );
      TEST_ASSERT( writer.finish() == 1 );
      TEST_ASSERT( c.execute( "SELECT names FROM range_arrays" ).as< std::vector< std::string > >() == expected );

      pq::parameter captured;
      captured.bind( pq::as_array( std::vector< pq::binary >{ pq::to_binary( "a\0b", 3 ) } ) );
      const auto bytes = c.execute( "SELECT $1", captured );
      TEST_ASSERT( bytes.type( 0 ) == id::bytea_array );
      TEST_ASSERT( bytes.as< std::vector< pq::binary > >() == std::vector< pq::binary >{ pq::to_binary( "a\0b", 3 ) } );
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();
      const auto connection = tao::pq::connection::create( connection_string );
      check_scalar_buffers( *connection );
      check_byte_arrays( *connection );
      check_array_ranges( *connection );

      {
         // Pass the array literal through text so PostgreSQL does not parse the elements as boxes.
         const std::vector< box_text > values{ { "caf\xc3\xa9;\"" }, { "\xe2\x82\xac\\," } };
         const auto result = connection->execute( "SELECT $1::text", values );
         TEST_ASSERT( result.as< std::string >().contains( R"(";")" ) );
         TEST_ASSERT( result.as< std::vector< box_text > >() == values );
      }

      {
         std::array< char[ 4 ], 2 > buffers{ "a", "b,c" };
         const std::vector< std::string > expected{ "a", "b,c" };
         const auto sql = "SELECT $1::text[]";
         TEST_ASSERT( connection->execute( sql, buffers ).as< std::vector< std::string > >() == expected );
         TEST_ASSERT( connection->execute( sql, tao::pq::as_array( buffers ) ).as< std::vector< std::string > >() == expected );
         TEST_ASSERT( connection->execute( sql, std::span{ buffers } ).as< std::vector< std::string > >() == expected );
         const tao::pq::parameter bound( buffers );
         TEST_ASSERT( connection->execute( sql, bound ).as< std::vector< std::string > >() == expected );

         // A const buffer must have exactly one NUL at the end. A mutable one still needs a terminator.
         const auto reject = []( const auto& operation ) {
            try {
               operation();
               TEST_FAILED;
            }
            catch( const std::invalid_argument& ) {
            }
         };
         reject( [ & ] { connection->execute( sql, std::as_const( buffers ) ); } );
         reject( [ & ] { (void)tao::pq::as_array( std::as_const( buffers ) ); } );
         buffers[ 1 ][ 3 ] = 'd';
         reject( [ & ] { connection->execute( sql, buffers ); } );
         reject( [ & ] { (void)tao::pq::as_array( buffers ); } );
      }

      {
         const auto inferred = connection->execute( "SELECT $1, $2", std::vector{ 1, 2 }, std::vector< std::string >{ "one", "two" } );
         TEST_ASSERT( inferred.type( 0 ) == tao::pq::oid::text );
         TEST_ASSERT( inferred.type( 1 ) == tao::pq::oid::text );

         using matrix = std::vector< std::vector< std::optional< int > > >;
         const matrix expected{ { 10, std::nullopt }, { 30, 40 } };
         const auto result = connection->execute( "SELECT '[-2:-1][0:1]={{10,NULL},{30,40}}'::int[]" );
         TEST_ASSERT( result.as< matrix >() == expected );

         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT '[-2:-1][0:1]={{10,NULL},{30,40}}'::int[]) TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().as< matrix >() == expected );
         TEST_ASSERT( !reader.get_row() );
      }

      {
         const box_text first{ "(1,1),(0,0)" };
         const box_text second{ "(3,3),(2,2)" };
         const std::vector< box_text > boxes{ first, second };
         const std::array< const box_text, 2 > fixed{ first, second };
         TEST_ASSERT( connection->execute( "SELECT $1::box[]", fixed ).as< std::vector< box_text > >() == boxes );
         TEST_ASSERT( connection->execute( "SELECT ARRAY[box '(1,1),(0,0)', box '(3,3),(2,2)']" ).as< std::vector< box_text > >() == boxes );
         TEST_ASSERT( connection->execute( "SELECT '[0:1]={(1,1),(0,0);(3,3),(2,2)}'::box[]" ).as< std::vector< box_text > >() == boxes );
         TEST_ASSERT( connection->execute( "SELECT $1::box[]", std::span{ boxes } ).as< std::vector< box_text > >() == boxes );

         using matrix = std::vector< std::vector< std::optional< box_text > > >;
         const matrix values{ { first, std::nullopt }, { second, first } };
         TEST_ASSERT( connection->execute( "SELECT $1::box[]", values ).as< matrix >() == values );
         TEST_ASSERT( connection->execute( "SELECT $1::box[]", tao::pq::as_array( values | std::views::reverse ) ).as< matrix >() == matrix{ values[ 1 ], values[ 0 ] } );

#if __cpp_lib_optional >= 202506L
         using box_ref = std::optional< const box_text& >;
         const std::vector< std::vector< box_ref > > refs{ { first, std::nullopt }, { second, first } };
         TEST_ASSERT( connection->execute( "SELECT $1::box[]", refs ).as< matrix >() == values );
#endif

         connection->execute( "CREATE TEMP TABLE tao_box_test ( boxes BOX[] )" );
         tao::pq::table_writer writer( connection->direct(), "COPY tao_box_test FROM STDIN" );
         writer.insert( values );
         TEST_ASSERT( writer.finish() == 1 );
         tao::pq::table_reader reader( connection->direct(), "COPY tao_box_test TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().as< matrix >() == values );
         TEST_ASSERT( !reader.get_row() );
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_array_test" );
         connection->execute( "CREATE TABLE tao_array_test ( a INTEGER[] )" );

         const std::array v{ 1, 0, 2, 4 };
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", v );

         std::vector v2 = { 42, 1701 };
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", v2 );

         v2.clear();
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 ), ( ARRAY[NULL::int] ), ( NULL )", v2 );

         // Each row has its own array shape. An array with a NULL element,
         // an empty array and a NULL array are three distinct results.
         using array = std::vector< std::optional< int > >;
         using value = std::optional< array >;
         const std::vector< value > expected{ array{ 1, 0, 2, 4 }, array{ 42, 1701 }, array{ std::nullopt }, array{}, std::nullopt };
         const std::string sql = "SELECT a FROM tao_array_test ORDER BY cardinality(a) DESC NULLS LAST";
         TEST_ASSERT( connection->execute( sql ).as_container< std::vector< value > >() == expected );
         tao::pq::table_reader reader( connection->direct(), "COPY (" + sql + ") TO STDOUT" );
         TEST_ASSERT( reader.as_container< std::vector< value > >() == expected );
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_array_test" );
         connection->execute( "CREATE TABLE tao_array_test ( a TEXT[] )" );

         using type = std::vector< std::optional< std::string > >;
         const type v = { "a;b", ";", "a;b;c", "FOO", "", "{BAR\\BAZ\"B,L;A}", "NULL", "null", "NuLl", std::nullopt, " leading", "trailing ", "\t", "\ntext\r", "\ftext\v", "\"", "\\", "caf\xc3\xa9,\"\\\xe2\x82\xac" };
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", v );
         TEST_ASSERT( connection->execute( "SELECT * FROM tao_array_test" ).as< type >() == v );

         connection->execute( "TRUNCATE tao_array_test" );
         tao::pq::table_writer writer( connection->direct(), "COPY tao_array_test FROM STDIN" );
         writer.insert( v );
         TEST_ASSERT( writer.finish() == 1 );
         TEST_ASSERT( connection->execute( "SELECT * FROM tao_array_test" ).as< type >() == v );
         tao::pq::table_reader reader( connection->direct(), "COPY tao_array_test TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().as< type >() == v );
         TEST_ASSERT( !reader.get_row() );
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_array_test" );
         connection->execute( "CREATE TABLE tao_array_test ( a TEXT[] )" );

         using type = std::vector< std::string >;
         const type v = { "FOO", "", "{BAR\\BAZ\"B,L;A}", "NULL" };
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", std::span{ v } );

         const auto r = connection->execute( "SELECT * FROM tao_array_test" ).as< type >();
         TEST_ASSERT( r.size() == 4 );
         TEST_ASSERT( r[ 0 ] == "FOO" );
         TEST_ASSERT( r[ 1 ].empty() );
         TEST_ASSERT( r[ 2 ] == "{BAR\\BAZ\"B,L;A}" );
         TEST_ASSERT( r[ 3 ] == "NULL" );
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_array_test" );
         connection->execute( "CREATE TABLE tao_array_test ( a TEXT[][] NOT NULL )" );

         using type = std::vector< std::set< std::string > >;
         const type v = { { "1", "F\"O\\O", "NULL" }, { "4", " XYZ ", "6" } };
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", v );

         const auto r = connection->execute( "SELECT * FROM tao_array_test" ).as< type >();
         TEST_ASSERT( r == v );
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_array_test" );
         connection->execute( "CREATE TABLE tao_array_test ( a TEXT[][] NOT NULL )" );

         using type = std::vector< std::set< std::tuple< std::string > > >;
         const type v = { { "1", "F\"O\\O", "NULL" }, { "4", " XYZ ", "6" } };
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", v );

         const auto r = connection->execute( "SELECT * FROM tao_array_test" ).as< type >();
         TEST_ASSERT( r == v );
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_array_test" );
         connection->execute( "CREATE TABLE tao_array_test ( a BYTEA[][] NOT NULL )" );

         using type = std::vector< tao::pq::binary >;
         const type v = { tao::pq::to_binary( "1" ),
                          tao::pq::binary(),
                          tao::pq::binary{ std::byte{ 0x00 }, std::byte{ 0x0f }, std::byte{ 0x80 }, std::byte{ 0xab }, std::byte{ 0xf0 } },
                          tao::pq::binary( 4096, std::byte{ 0xff } ),
                          tao::pq::to_binary( "F\"O\\O" ),
                          tao::pq::to_binary( "NU\0LL" ) };
         const auto bytes = connection->execute( "SELECT $1", v );
         TEST_ASSERT( bytes.type( 0 ) == tao::pq::oid::bytea_array );
         TEST_ASSERT( bytes.as< type >() == v );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", v );

         const auto r = connection->execute( "SELECT * FROM tao_array_test" ).as< type >();
         TEST_ASSERT( r == v );
      }

      {
         const std::string plain( 4096, 'x' );
         const std::string escaped = plain + ",\"\\";
         const std::vector< std::string > values{ plain, escaped, "NULL", "" };
         TEST_ASSERT( connection->execute( "SELECT $1::text[]", values ).as< std::vector< std::string > >() == values );

         std::vector< std::optional< std::string > > nullable( values.begin(), values.end() );
         nullable.emplace_back( std::nullopt );
         TEST_ASSERT( connection->execute( "SELECT $1::text[]", nullable ).as< decltype( nullable ) >() == nullable );
      }

      {
         connection->execute( "DROP TABLE IF EXISTS tao_array_test" );
         connection->execute( "CREATE TABLE tao_array_test ( a INTEGER NOT NULL )" );

         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 1 );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 2 );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 3 );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 4 );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 5 );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 6 );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 7 );
         connection->execute( "INSERT INTO tao_array_test VALUES ( $1 )", 8 );

         const auto result = connection->execute( "SELECT * FROM tao_array_test WHERE a = ANY( $1 ) ORDER BY a", std::array{ 2, 3, 5, 6, 9 } );
         TEST_ASSERT( result.as_container< std::vector< int > >() == std::vector< int >{ 2, 3, 5, 6 } );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
