// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/result_traits.hpp"
#include "utils/run.hpp"

#include <cstddef>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <libpq-events.h>
#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace example
{
   template< typename T >
   struct explicit_move
   {
      T value;

      explicit explicit_move( T v )
         : value( std::move( v ) )
      {}

      explicit explicit_move( explicit_move&& ) = default;

      static auto from_taopq( T v ) -> explicit_move
      {
         return explicit_move( std::move( v ) );
      }
   };

   struct rejected
   {};

   struct custom_error
      : tao::pq::conversion_error
   {
      using conversion_error::conversion_error;
   };

   struct checked
   {
      static auto from_taopq( const std::string& input ) -> checked
      {
         if( input == "bad" ) {
            throw custom_error( "application conversion failed" );
         }
         if( input == "delegate" ) {
            (void)tao::pq::result_traits< int >::from( input.c_str() );
         }
         tao::pq::conversion_error error( "custom conversion" );
         error.diagnostics = { .row = 4, .column = 2, .column_name = "source", .array_indices = { 3, 1 } };
         throw error;
      }
   };

   struct item
   {
      std::string name;
      unsigned quantity;
   };

   struct redirect
   {
      static inline std::function< void() > change_view;

      static auto from_taopq( int ) -> redirect
      {
         std::exchange( change_view, {} )();
         return {};
      }
   };
}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::item > = true;

template<>
struct tao::pq::result_traits< example::rejected >
{
   static constexpr bool self_contained = true;

   static auto from( const char* ) -> example::rejected
   {
      throw std::invalid_argument( "application conversion failed" );
   }
};

namespace
{
   static_assert( std::is_void_v< decltype( std::declval< const tao::pq::result& >().expect_rows( 0 ) ) > );
   static_assert( std::is_void_v< decltype( std::declval< const tao::pq::result& >().expect_columns( 0 ) ) > );
   static_assert( std::is_void_v< decltype( std::declval< const tao::pq::result& >().expect_rows_affected( 0 ) ) > );

   template< typename Exception >
   void check_exception( const auto& operation, const std::string_view message = {} )
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
         if( !message.empty() ) {
            TEST_ASSERT( e.what() == message );
         }
      }
   }

   void check_row_errors( const auto& row )
   {
      // The row contains 'bad', NULL and '{bad}'. Neither pair is entirely NULL.
      using details = std::pair< int, std::optional< std::string > >;
      check_exception< tao::pq::result_error >( [ & ] { return row.template as< int >(); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row.template get< int >( 0 ); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row.template optional< details >( 0 ); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row.template optional< details >( 1 ); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row[ 1 ].template as< int >(); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row.template get< std::vector< int > >( 2 ); } );
      check_exception< std::invalid_argument >( [ & ] { return row.template get< example::rejected >( 0 ); } );
      check_exception< std::invalid_argument >( [ & ] { return row.template optional< example::rejected >( 0 ); } );
      check_exception< std::invalid_argument >( [ & ] { return row.template get< std::vector< example::rejected > >( 2 ); } );
      check_exception< example::custom_error >( [ & ] { return row.template optional< example::checked >( 0 ); }, "application conversion failed" );
      check_exception< example::custom_error >( [ & ] { return row.template get< std::vector< example::checked > >( 2 ); }, "application conversion failed" );
      check_exception< tao::pq::conversion_error >( [ & ] { return row.template get< example::checked >( 2 ); }, "custom conversion" );
      check_exception< std::out_of_range >( [ & ] { return row.at( 3 ); } );
      TEST_ASSERT( !row[ 1 ].template optional< int >() );
   }

   auto check_conversion( const auto& operation, const tao::pq::conversion_diagnostics& expected ) -> tao::pq::conversion_error
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const tao::pq::conversion_error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( tao::pq::conversion_error ) );
         TEST_ASSERT( e.diagnostics.row == expected.row );
         TEST_ASSERT( e.diagnostics.column == expected.column );
         TEST_ASSERT( e.diagnostics.column_name == expected.column_name );
         TEST_ASSERT( e.diagnostics.array_indices == expected.array_indices );
         return e;
      }
   }

   void check_reassigned_view( const auto& source, const tao::pq::conversion_diagnostics& expected )
   {
      // The first element changes the caller's view. The second fails to parse.
      for( const bool shorten : { false, true } ) {
         auto view = source;
         example::redirect::change_view = [ & ] { view = shorten ? source.slice( 0, 1 ) : source.slice( 1, 2 ); };
         check_conversion( [ & ] { return view.template get< std::vector< example::redirect > >( 1 ); }, expected );
         TEST_ASSERT( view.columns() == ( shorten ? 1U : 2U ) );
      }
      TEST_ASSERT( source[ 1 ].view() == "{1,bad}" );
   }

   void check_conversion_diagnostics( tao::pq::connection& connection )
   {
      const auto original = connection.execute( "SELECT NULL, $1 AS original, NULL AS other", "{1,bad}" );
      check_reassigned_view( original[ 0 ], { .row = 0, .column = 1, .column_name = "original", .array_indices = { 1 } } );
      {
         tao::pq::table_reader reader( connection.direct(), "COPY (SELECT NULL, '{1,bad}', NULL) TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         check_reassigned_view( reader.row(), { .column = 1, .array_indices = { 1 } } );
         TEST_ASSERT( !reader.get_row() );
      }

      const auto rows = connection.execute( "SELECT * FROM (VALUES ($1, $2), ($3, $4)) AS items(name, quantity) ORDER BY name", "a", 1, "b", -1 );
      const auto quantity = check_conversion( [ & ] { return rows.as_container< std::vector< example::item > >(); }, { .row = 1, .column = 1, .column_name = "quantity" } );
      TEST_ASSERT( std::string_view( quantity.what() ).contains( "unexpected minus sign" ) );
      TEST_ASSERT( rows[ 1 ].get< int >( 1 ) == -1 );

      // Use different indices to check the order of the dimensions. The
      // exception must own its column name and indices after the result dies.
      using matrix = std::vector< std::vector< std::optional< int > > >;
      const auto read_counts = [ & ] {
         const auto values = connection.execute( "SELECT NULL, $1 AS counts", "{{1,2},{3x,4}}" );
         return values[ 0 ].slice( 1, 1 ).as< matrix >();
      };
      const auto failure = check_conversion( read_counts, { .row = 0, .column = 1, .column_name = "counts", .array_indices = { 1, 0 } } );
      TEST_ASSERT( std::string_view( failure.what() ) == "row 0, column 1 ('counts'): array element [1][0]: cannot convert '3x' to int: trailing characters" );

      const auto origin = check_conversion( [] { return tao::pq::result_traits< int >::from( "3x" ); }, {} ).location();
      TEST_ASSERT( origin.line() != 0 );
      TEST_ASSERT( std::string_view( failure.location().file_name() ) == origin.file_name() );
      TEST_ASSERT( failure.location().line() == origin.line() );

      auto snapshot = failure.diagnostics;
      snapshot.column_name.reset();
      snapshot.array_indices.clear();
      TEST_ASSERT( ( failure.diagnostics.column_name == "counts" ) && ( failure.diagnostics.array_indices.size() == 2 ) );

      using checked_array = std::vector< example::checked >;
      const auto inputs = connection.execute( "SELECT $1 AS delegated, $2 AS custom", "{delegate}", "{custom}" );

      // The public from() inside user code already produced a complete exception.
      const auto nested = check_conversion( [ & ] { return inputs[ 0 ][ 0 ].as< checked_array >(); }, {} );
      TEST_ASSERT( std::string_view( nested.what() ).contains( "invalid number" ) );

      // Neither the array nor the field may overwrite the application's coordinates.
      const auto supplied = check_conversion( [ & ] { return inputs[ 0 ][ 1 ].as< checked_array >(); }, { .row = 4, .column = 2, .column_name = "source", .array_indices = { 3, 1 } } );
      TEST_ASSERT( std::string_view( supplied.what() ) == "custom conversion" );

      tao::pq::table_reader reader( connection.direct(), "COPY (SELECT NULL, '{{1,2},{3x,4}}') TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      const auto copy = check_conversion( [ & ] { return reader.row().slice( 1, 1 )[ 0 ].as< matrix >(); }, { .column = 1, .array_indices = { 1, 0 } } );
      TEST_ASSERT( std::string_view( copy.what() ).starts_with( "COPY column 1: array element [1][0]" ) );
      TEST_ASSERT( reader.row()[ 1 ].view() == "{{1,2},{3x,4}}" );
      TEST_ASSERT( !reader.get_row() );
   }

   void check_optional_conversions( tao::pq::connection& connection )
   {
      using namespace tao::pq::test;
      using scalar = example::explicit_move< int >;
      using composite = example::explicit_move< std::pair< int, int > >;
      static_assert( check_with_optional< scalar, conversion::direct, lifetime::self_contained >() );
      static_assert( check_with_optional< composite, conversion::composite, lifetime::self_contained, 2 >() );

      const auto check_row = []( const auto& row ) {
         const auto first = row.template optional< scalar >( 0 );
         TEST_ASSERT( first && ( first->value == 1 ) );
         const auto both = row.template optional< composite >();
         TEST_ASSERT( both && ( both->value == std::pair{ 1, 2 } ) );
      };

      const auto rows = connection.execute( "SELECT 1, 2" );
      check_row( rows[ 0 ] );
      const auto both = rows.optional< composite >();
      TEST_ASSERT( both && ( both->value == std::pair{ 1, 2 } ) );
      TEST_ASSERT( !connection.execute( "SELECT 1 WHERE FALSE" ).optional< scalar >() );
      const auto nullable = connection.execute( "SELECT NULL" ).optional< std::optional< scalar > >();
      TEST_ASSERT( nullable && !*nullable );

      tao::pq::table_reader reader( connection.direct(), "COPY (SELECT 1, 2) TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      check_row( reader.row() );
      TEST_ASSERT( !reader.get_row() );
   }

   void check_temporary_results( tao::pq::connection& connection )
   {
      const auto id = connection.execute( "SELECT 1, 42" )[ 0 ][ 1 ].as< int >();
      const auto name = connection.execute( "SELECT 'Ada' AS name" ).at( 0 ).at( "name" ).as< std::string >();
      TEST_ASSERT( ( id == 42 ) && ( name == "Ada" ) );
      TEST_ASSERT( connection.execute( "SELECT NULL" )[ 0 ][ 0 ].is_null() );
      TEST_ASSERT( !connection.execute( "SELECT NULL" ).at( 0 ).optional< int >() );
      TEST_ASSERT( connection.execute( "SELECT 'Ada'" )[ 0 ][ 0 ].view() == "Ada" );
      check_exception< std::out_of_range >( [ & ] { return connection.execute( "SELECT 1" ).at( 1 ).as< int >(); } );
      check_exception< std::out_of_range >( [ & ] { return connection.execute( "SELECT 1" )[ 0 ].at( 1 ).as< int >(); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return connection.execute( "SELECT 'bad'" )[ 0 ][ 0 ].as< int >(); } );
   }

   void check_empty_results( tao::pq::connection& connection )
   {
      const auto one = connection.execute( "SELECT 1 WHERE FALSE" );
      TEST_ASSERT( one.as_container< std::vector< std::optional< int > > >().empty() );
      check_exception< tao::pq::result_error >( [ & ] { return one.optional< std::pair< int, int > >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return one.as_container< std::map< int, int > >(); } );

      const auto two = connection.execute( "SELECT 1, 2 WHERE FALSE" );
      TEST_ASSERT( !two.optional< std::pair< int, int > >() );
      TEST_ASSERT( two.as_container< std::map< int, int > >().empty() );
      check_exception< tao::pq::result_error >( [ & ] { return two.optional< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return two.as_container< std::vector< std::optional< int > > >(); } );

      const auto command = connection.execute( "RESET application_name" );
      check_exception< tao::pq::result_error >( [ & ] { return command.optional< int >(); } );
   }

   void check_containers( tao::pq::connection& connection )
   {
      const auto values = connection.execute( "VALUES (2), (1), (2) ORDER BY 1" );
      TEST_ASSERT( values.columns() == 1 );
      TEST_ASSERT( values.as_container< std::vector< int > >() == std::vector< int >{ 1, 2, 2 } );
      TEST_ASSERT( values.as_container< std::list< int > >() == std::list< int >{ 1, 2, 2 } );
      const auto descending = values.as_container< std::set< int, std::greater< int > > >();
      TEST_ASSERT( ( descending.size() == 2 ) && ( *descending.begin() == 2 ) );
      TEST_ASSERT( values.as_container< std::multiset< int > >().count( 2 ) == 2 );
      TEST_ASSERT( values.as_container< std::unordered_set< int > >().size() == 2 );
      TEST_ASSERT( values.as_container< std::unordered_multiset< int > >().count( 2 ) == 2 );

      const std::string sql = "VALUES (1, 10), (1, 11), (2, 20) ORDER BY 1, 2";
      const auto pairs = connection.execute( sql );
      TEST_ASSERT( pairs.columns() == 2 );
      using descending_map = std::map< int, int, std::greater<> >;
      const descending_map expected{ { 1, 10 }, { 2, 20 } };
      TEST_ASSERT( pairs.as_container< descending_map >() == expected );
      tao::pq::table_reader reader( connection.direct(), "COPY (" + sql + ") TO STDOUT" );
      TEST_ASSERT( reader.as_container< descending_map >() == expected );
      TEST_ASSERT( pairs.as_container< std::multimap< int, int > >().count( 1 ) == 2 );
      TEST_ASSERT( pairs.as_container< std::unordered_map< int, int > >().at( 1 ) == 10 );
      TEST_ASSERT( pairs.as_container< std::unordered_multimap< int, int > >().count( 1 ) == 2 );

      const auto views = pairs.as_container< std::map< std::string_view, std::string_view > >();
      TEST_ASSERT( ( views.size() == 2 ) && ( views.begin()->first.data() == pairs.get( 0, 0 ) ) );
      TEST_ASSERT( views.at( "1" ).data() == pairs.get( 0, 1 ) );

      using rows = std::list< std::tuple< int, int, int, int > >;
      const auto collected = connection.execute( "VALUES (1, 2, 3, 4), (5, 6, 7, 8) ORDER BY 1" ).as_container< rows >();
      TEST_ASSERT( collected == rows{ { 1, 2, 3, 4 }, { 5, 6, 7, 8 } } );
   }

   void check_assertions( tao::pq::connection& connection )
   {
      using tao::pq::result_error;
      const auto empty = connection.execute( "SELECT 1, 2 WHERE FALSE" );
      empty.expect_rows( 0 );
      empty.expect_columns( 2 );
      empty.expect_rows_affected( 0 );
      check_exception< result_error >( [ & ] { empty.expect_rows( 1 ); }, "unexpected number of rows: expected 1, got 0" );
      check_exception< result_error >( [ & ] { empty.expect_columns( 3 ); }, "unexpected number of columns: expected 3, got 2" );

      const auto no_fields = connection.execute( "SELECT FROM generate_series(1,3)" );
      no_fields.expect_rows( 3 );
      no_fields.expect_columns( 0 );
      const auto id = connection.prepare( "assert_shape", "SELECT 1, 2" );
      connection.describe( id ).expect_columns( 2 );

      const auto ddl = connection.execute( "CREATE TEMP TABLE assertion_test (n integer)" );
      ddl.expect_rows( 0 );
      ddl.expect_columns( 0 );
      check_exception< std::logic_error >( [ & ] { ddl.expect_rows_affected( 0 ); } );
      connection.execute( "INSERT INTO assertion_test VALUES (1), (2)" ).expect_rows_affected( 2 );
      connection.execute( "DELETE FROM assertion_test WHERE FALSE" ).expect_rows_affected( 0 );

      const auto tr = connection.transaction();
      const auto update = tr->execute( "UPDATE assertion_test SET n = n + 1" );
      update.expect_rows( 0 );
      update.expect_columns( 0 );
      check_exception< result_error >( [ & ] { update.expect_rows_affected( 1 ); }, "unexpected number of affected rows: expected 1, got 2" );
      update.expect_rows_affected( 2 );
      const auto returned = tr->execute( "DELETE FROM assertion_test RETURNING n" );
      returned.expect_rows( 2 );
      returned.expect_columns( 1 );
      returned.expect_rows_affected( 2 );
      check_exception< result_error >( [ & ] { returned.expect_rows( 0 ); } );
      TEST_ASSERT( ( returned[ 0 ].as< int >() + returned[ 1 ].as< int >() ) == 5 );
      tr->execute( "SELECT * FROM assertion_test" ).expect_rows( 0 );
      tr->rollback();
      TEST_ASSERT( connection.execute( "SELECT sum(n) FROM assertion_test" ).as< int >() == 3 );
   }

   void check_stream_assertions( tao::pq::connection& connection )
   {
      const auto tr = connection.direct();
      tr->send( "SELECT generate_series(1,2)" );
      tr->set_chunk_mode( { .rows_per_chunk = 1 } );
      const auto first = tr->get_result();
      first.expect_rows( 1 );
      first.expect_columns( 1 );
      check_exception< tao::pq::result_error >( [ & ] { first.expect_rows( 2 ); } );
      tr->get_result().expect_rows( 1 );
      tr->get_result().expect_rows( 0 );

      tr->send( "SELECT generate_series(1,3)" );
      tr->set_chunk_mode( { .rows_per_chunk = 2 } );
      tr->get_result().expect_rows( 2 );
      tr->get_result().expect_rows( 1 );
      tr->get_result().expect_rows( 0 );
   }

   void check_metadata_bounds( const auto& source, const std::size_t column )
   {
      check_exception< std::out_of_range >( [ & ] { return source.type( column ); } );
      check_exception< std::out_of_range >( [ & ] { return source.type_modifier( column ); } );
      check_exception< std::out_of_range >( [ & ] { return source.table( column ); } );
      check_exception< std::out_of_range >( [ & ] { return source.table_column( column ); } );
   }

   void check_metadata( tao::pq::connection& connection )
   {
      using tao::pq::oid;
      const auto tr = connection.transaction();
      const auto ddl = tr->execute( "CREATE TEMP TABLE metadata_test (id integer, obsolete text, name varchar(12))" );
      TEST_ASSERT( ddl.command_tag() == "CREATE TABLE" );
      check_metadata_bounds( ddl, 0 );
      tr->execute( "ALTER TABLE metadata_test DROP COLUMN obsolete" );
      const auto table = static_cast< oid >( tr->execute( "SELECT 'pg_temp.metadata_test'::regclass::oid" ).as< unsigned >() );
      const auto inserted = tr->execute( "INSERT INTO metadata_test VALUES (1, 'Ada') RETURNING name" );
      TEST_ASSERT( inserted.command_tag() == "INSERT 0 1" );
      TEST_ASSERT( inserted.table( 0 ) == table );
      TEST_ASSERT( inserted.table_column( 0 ) == 3 );

      const auto empty = tr->execute( "SELECT name, NULL::text FROM metadata_test WHERE FALSE" );
      TEST_ASSERT( empty.empty() && ( empty.command_tag() == "SELECT 0" ) );
      TEST_ASSERT( ( empty.table( 0 ) == table ) && ( empty.table_column( 0 ) == 3 ) );
      TEST_ASSERT( ( empty.type( 1 ) == oid::text ) && ( empty.type_modifier( 1 ) == -1 ) );
      check_metadata_bounds( empty, 2 );
      check_metadata_bounds( empty, std::numeric_limits< std::size_t >::max() );

      const auto rows = tr->execute( "SELECT upper(name), name AS alias, id FROM metadata_test" );
      TEST_ASSERT( rows.command_tag() == "SELECT 1" );
      TEST_ASSERT( rows.type( 0 ) == oid::text );
      TEST_ASSERT( ( rows.table( 0 ) == oid::invalid ) && ( rows.table_column( 0 ) == 0 ) );
      TEST_ASSERT( rows.table_column( 2 ) == 1 );
      const auto slice = rows[ 0 ].slice( 0, 2 ).slice( 1, 1 );
      TEST_ASSERT( ( slice.type( 0 ) == rows.type( 1 ) ) && ( slice.type( 0 ) != oid::text ) );
      TEST_ASSERT( slice.type_modifier( 0 ) == 16 );  // varchar(12) includes a four-byte header.
      TEST_ASSERT( ( slice.table( 0 ) == table ) && ( slice.table_column( 0 ) == 3 ) );
      check_metadata_bounds( slice, 1 );
      check_metadata_bounds( slice, std::numeric_limits< std::size_t >::max() );
      const auto field = rows[ 0 ].slice( 1, 1 )[ "alias" ];
      TEST_ASSERT( ( field.index() == 0 ) && ( field.table_column() == 3 ) );
      TEST_ASSERT( ( field.table() == table ) && ( field.type() == rows.type( 1 ) ) );
      TEST_ASSERT( field.type_modifier() == rows.type_modifier( 1 ) );
      TEST_ASSERT( ( field.view() == "Ada" ) && ( field.size() == 3 ) );
      TEST_ASSERT( field.view().data() == rows.get( 0, 1 ) );
      TEST_ASSERT( tr->execute( "UPDATE metadata_test SET name = NULL" ).command_tag() == "UPDATE 1" );
      TEST_ASSERT( tr->execute( "DELETE FROM metadata_test" ).command_tag() == "DELETE 1" );
      tr->rollback();
   }

   void check_field_views( tao::pq::connection& connection )
   {
      const auto rows = connection.execute( "SELECT '', NULL::text, chr(8364), repeat('x', 65536), decode('00ff', 'hex')" );
      const auto row = rows[ 0 ];
      TEST_ASSERT( !row[ 0 ].is_null() && ( row[ 0 ].size() == 0 ) && row[ 0 ].view().empty() );
      TEST_ASSERT( row[ 1 ].is_null() && ( row[ 1 ].size() == 0 ) && ( row[ 1 ].type() == tao::pq::oid::text ) );
      check_exception< tao::pq::conversion_error >( [ & ] { return row[ 1 ].view(); } );
      TEST_ASSERT( ( row[ 2 ].size() == 3 ) && ( row[ 2 ].view() == "\xe2\x82\xac" ) );
      TEST_ASSERT( ( row[ 3 ].size() == 65536 ) && ( row[ 3 ].view() == std::string( 65536, 'x' ) ) );
      TEST_ASSERT( row[ 4 ].type() == tao::pq::oid::bytea );
      TEST_ASSERT( ( row[ 4 ].view() == std::string_view( row[ 4 ].get() ) ) && ( row[ 4 ].size() > 2 ) );
      check_exception< std::out_of_range >( [ & ] { return row.slice( 0, 1 )[ 1 ].size(); } );
      check_exception< std::out_of_range >( [ & ] { return row.slice( 0, 1 )[ 1 ].view(); } );
   }

   void check_text_lengths( tao::pq::connection& connection )
   {
      // PostgreSQL text cannot contain a zero byte. Give libpq a synthetic
      // value so a C-string scan and the stored length yield different results.
      auto rows = connection.execute( "SELECT 'prefix', 'value', NULL::text, ''" );
      char text[] = "a\0bc";
      const std::string_view expected( text, sizeof( text ) - 1 );
      TEST_ASSERT( PQsetvalue( rows.underlying_raw_ptr(), 0, 1, text, sizeof( text ) - 1 ) == 1 );

      const auto slice = rows[ 0 ].slice( 1, 3 );
      const auto field = slice[ 0 ];
      TEST_ASSERT( field.view() == expected );
      TEST_ASSERT( field.as< std::string_view >() == expected );
      TEST_ASSERT( field.as< std::string_view >().data() == field.get() );
      TEST_ASSERT( slice.get< std::string >( 0 ) == expected );
      TEST_ASSERT( field.optional< std::string >() == expected );
      using wrapped = std::tuple< std::string_view >;
      TEST_ASSERT( std::get< 0 >( slice.optional< wrapped >( 0 ).value() ) == expected );
      TEST_ASSERT( slice.get< example::explicit_move< std::string_view > >( 0 ).value == expected );
      TEST_ASSERT( !slice.optional< std::string_view >( 1 ) );
      TEST_ASSERT( slice.optional< std::string_view >( 2 ).value().empty() );
   }

   void check_native_ownership()
   {
      struct events
      {
         const PGresult* current = nullptr;
         int destroyed = 0;
      } observed;
      const auto track = []( const PGEventId id, void* info, void* data ) noexcept {
         auto& state = *static_cast< events* >( data );
         if( id == PGEVT_RESULTCREATE ) {
            state.current = static_cast< PGEventResultCreate* >( info )->result;
         }
         else if( id == PGEVT_RESULTDESTROY ) {
            state.current = nullptr;
            ++state.destroyed;
         }
         return 1;
      };

      std::optional< tao::pq::result > retained;
      {
         const auto connection = tao::pq::connection::create( tao::pq::internal::test_database() );
         TEST_ASSERT( PQregisterEventProc( connection->underlying_raw_ptr(), track, "ownership", &observed ) );
         const auto tr = connection->direct();
         tr->send( "SELECT 1/0" );
         check_exception< tao::pq::division_by_zero >( [ & ] { return tr->get_result(); } );
         TEST_ASSERT( !observed.current && ( observed.destroyed == 1 ) );

         const auto result = tr->execute( "SELECT 42" );
         TEST_ASSERT( observed.current && ( result.underlying_raw_ptr() == observed.current ) );
         retained = result;
      }
      TEST_ASSERT( ( observed.destroyed == 1 ) && ( retained->underlying_raw_ptr() == observed.current ) );
      TEST_ASSERT( retained->as< int >() == 42 );
      const auto row = retained->at( 0 );
      const auto it = retained->begin();
      const auto typed = retained->iter< int >();
      const auto base = retained->iter< int >().base();
      auto owner = retained;
      retained.reset();
      TEST_ASSERT( ( row.as< int >() == 42 ) && ( it->as< int >() == 42 ) && ( typed.front() == 42 ) );
      TEST_ASSERT( ( base.size() == 1 ) && ( base.front().get( 0 ) == owner->get( 0, 0 ) ) );
      // None of the views keeps the native result alive.
      owner.reset();
      TEST_ASSERT( !observed.current && ( observed.destroyed == 2 ) );
   }

   void check_assignment( tao::pq::connection& connection )
   {
      using tao::pq::result;
      auto source = connection.execute( "VALUES ('Ada', 1), ('Grace', 2)" );
      const auto* native = source.underlying_raw_ptr();
      const auto row = source.at( 1 );
      const auto field = row.at( 0 );
      const auto text = field.view();
      const auto it = source.begin();
      const auto last = source.end();
      const auto typed = source.iter< std::tuple< std::string_view, int > >();
      const auto slice = row.slice( 0, 1 );
      const auto column = slice.begin();
      const auto first = typed.begin();
      const auto check_views = [ & ] {
         TEST_ASSERT( ( row.get< int >( 1 ) == 2 ) && ( field.view() == "Grace" ) && ( text == "Grace" ) );
         TEST_ASSERT( ( slice.as< std::string_view >() == "Grace" ) && ( column->view() == "Grace" ) );
         TEST_ASSERT( ( it->columns() == 2 ) && ( it->get< int >( 1 ) == 1 ) );
         TEST_ASSERT( ( typed.size() == 2 ) && ( std::get< 0 >( *first ) == "Ada" ) && ( std::get< 0 >( typed.back() ) == "Grace" ) );
      };
      const auto check_source = [ & ] {
         TEST_ASSERT( source.underlying_raw_ptr() == native );
         TEST_ASSERT( ( source.size() == 2 ) && ( source.columns() == 2 ) );
         check_views();
      };

      const auto copy = source;
      const auto moved = static_cast< result&& >( source );
      TEST_ASSERT( ( copy.underlying_raw_ptr() == native ) && ( moved.underlying_raw_ptr() == native ) );
      check_source();

      auto target = connection.execute( "SELECT 42 AS answer" );
      const auto previous = target.at( 0 );
      const auto retained = target;
      target = source;
      TEST_ASSERT( ( target.underlying_raw_ptr() == native ) && ( target.size() == 2 ) && ( target.columns() == 2 ) );
      TEST_ASSERT( ( previous.name( 0 ) == "answer" ) && ( previous.as< int >() == 42 ) );
      check_source();

      target = connection.execute( "CREATE TEMP TABLE assignment_test (id integer)" );
      TEST_ASSERT( ( target.status() == tao::pq::result_status::command_ok ) && ( target.command_tag() == "CREATE TABLE" ) );
      TEST_ASSERT( target.empty() && ( target.columns() == 0 ) );
      target = static_cast< result&& >( source );
      TEST_ASSERT( ( target.underlying_raw_ptr() == native ) && ( target.size() == 2 ) && ( target.columns() == 2 ) );
      TEST_ASSERT( target.at( 1 ).get< int >( 1 ) == 2 );
      check_source();

      auto& alias = source;
      source = alias;
      check_source();
      source = static_cast< result&& >( alias );
      check_source();

      const auto id = connection.prepare( "assignment_query", "SELECT $1::integer AS number" );
      auto description = connection.describe( id );
      const auto reverse = target.rbegin();
      std::swap( description, target );
      TEST_ASSERT( target.empty() && ( target.columns() == 1 ) && ( target.name( 0 ) == "number" ) );
      TEST_ASSERT( ( target.parameters() == 1 ) && ( target.parameter_type( 0 ) == tao::pq::oid::int4 ) );
      TEST_ASSERT( ( description.underlying_raw_ptr() == native ) && ( description.size() == 2 ) && ( description.columns() == 2 ) );
      TEST_ASSERT( description.parameters() == 0 );
      TEST_ASSERT( reverse->get< int >( 1 ) == 2 );

      std::optional< result > slot;
      const std::optional< result > saved = retained;
      slot = saved;
      TEST_ASSERT( slot && ( slot->as< int >() == 42 ) );
      slot = std::optional< result >( description );
      TEST_ASSERT( slot && ( slot->underlying_raw_ptr() == native ) );
      slot = saved;
      TEST_ASSERT( slot->as< int >() == 42 );
      check_source();

      source = retained;
      TEST_ASSERT( source.as< int >() == 42 );
      TEST_ASSERT( it == copy.begin() );
      TEST_ASSERT( ( copy.end() - it ) == 2 );
      TEST_ASSERT( ( last - 1 )->get( 0 ) == copy.get( 1, 0 ) );
      check_views();
   }

   void run()
   {
      check_native_ownership();
      const auto connection = tao::pq::connection::create( tao::pq::internal::test_database() );
      check_optional_conversions( *connection );
      check_conversion_diagnostics( *connection );
      check_temporary_results( *connection );
      check_empty_results( *connection );
      check_containers( *connection );
      check_assertions( *connection );
      check_stream_assertions( *connection );
      check_metadata( *connection );
      check_field_views( *connection );
      check_text_lengths( *connection );
      check_assignment( *connection );

      TEST_THROWS( connection->execute( "SELECT NULL" ).is_null( 0, 1 ) );
      TEST_THROWS( connection->execute( "SELECT NULL" ).is_null( 1, 0 ) );
      const auto nulls = connection->execute( "SELECT NULL" );
      TEST_ASSERT( nulls.is_null( 0, 0 ) );
      TEST_THROWS( nulls.get( 0, 0 ) );
      TEST_THROWS( nulls.get( 0, 1 ) );
      TEST_THROWS( nulls.get( 1, 0 ) );
      TEST_ASSERT( nulls[ 0 ].is_null( 0 ) );
      TEST_THROWS( nulls[ 0 ].is_null( 1 ) );
      TEST_ASSERT( nulls[ 0 ][ 0 ].is_null() );
      TEST_ASSERT( nulls[ 0 ][ 0 ] == tao::pq::null );
      TEST_ASSERT( tao::pq::null == nulls[ 0 ][ 0 ] );
      TEST_ASSERT( !( nulls[ 0 ][ 0 ] != tao::pq::null ) );
      TEST_ASSERT( !( tao::pq::null != nulls[ 0 ][ 0 ] ) );
      TEST_THROWS( nulls[ 0 ].at( 1 ) );
      TEST_THROWS( nulls.at( 1 )[ 1 ] );

      const auto numbers = connection->execute( "SELECT 42" );
      TEST_ASSERT( !connection->execute( "SELECT 42" ).is_null( 0, 0 ) );
      TEST_THROWS( connection->execute( "SELECT 42" ).is_null( 0, 1 ) );
      TEST_THROWS( connection->execute( "SELECT 42" ).is_null( 1, 0 ) );
      TEST_ASSERT( numbers.get( 0, 0 ) == std::string( "42" ) );
      TEST_THROWS( numbers.get( 0, 1 ) );
      TEST_THROWS( numbers.get( 1, 0 ) );
      TEST_ASSERT( !numbers[ 0 ].is_null( 0 ) );
      TEST_THROWS( numbers[ 0 ].is_null( 1 ) );
      TEST_ASSERT( !numbers[ 0 ][ 0 ].is_null() );
      TEST_ASSERT( numbers[ 0 ][ 0 ] != tao::pq::null );
      TEST_ASSERT( tao::pq::null != numbers[ 0 ][ 0 ] );
      TEST_ASSERT( !( numbers[ 0 ][ 0 ] == tao::pq::null ) );
      TEST_ASSERT( !( tao::pq::null == numbers[ 0 ][ 0 ] ) );
      TEST_THROWS( numbers[ 0 ].at( 1 ) );
      TEST_THROWS( numbers.at( 1 )[ 1 ] );

      const auto text = numbers.as< std::string_view >();
      const auto views = numbers.as_container< std::vector< std::string_view > >();
      TEST_ASSERT( text == "42" );
      TEST_ASSERT( ( views.size() == 1 ) && ( views.front() == text ) && ( views.front().data() == text.data() ) );
      TEST_ASSERT( numbers[ 0 ][ 0 ].as< std::string_view >() == text );
      TEST_ASSERT( connection->execute( "SELECT 42" ).as< std::string >() == "42" );

      int sum = 0;
      for( const auto row : connection->execute( "VALUES (1), (2)" ) ) {
         sum += row.as< int >();
      }
      TEST_ASSERT( sum == 3 );

      TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( connection->execute( "SELECT 1764" ).optional< int >() == 1764 );
      TEST_ASSERT( !connection->execute( "SELECT 64 WHERE FALSE" ).optional< int >() );
      TEST_ASSERT( !connection->execute( "SELECT NULL" ).as< std::optional< int > >() );

      TEST_ASSERT( connection->execute( "SELECT 42" ).as< std::tuple< int > >() == std::tuple< int >( 42 ) );
      TEST_ASSERT( connection->execute( "SELECT 42" ).as< std::tuple< std::optional< int > > >() == std::tuple< std::optional< int > >( 42 ) );
      TEST_ASSERT( connection->execute( "SELECT NULL" ).as< std::tuple< std::optional< int > > >() == std::tuple< std::optional< int > >( std::nullopt ) );
      TEST_THROWS( connection->execute( "SELECT NULL" ).as< std::tuple< int > >() );

      TEST_ASSERT( connection->execute( "SELECT 1, 2" ).as< std::pair< int, int > >() == std::pair< int, int >( 1, 2 ) );
      TEST_ASSERT( connection->execute( "SELECT 1, 2, 3, 4" ).as< std::tuple< int, int, int, int > >() == std::tuple< int, int, int, int >( 1, 2, 3, 4 ) );

      TEST_THROWS( connection->execute( "SELECT 42" ).as< bool >() );

      const auto result = connection->execute( "SELECT 1 AS a, 2 AS B, 3 AS \"C\"" );

      TEST_ASSERT( result.has_rows_affected() );
      TEST_ASSERT( !result.empty() );
      TEST_ASSERT( result.size() == 1 );
      TEST_ASSERT( result.columns() == 3 );
      TEST_ASSERT( result.at( 0 ).columns() == 3 );
      TEST_THROWS( result.at( 1 ) );

      TEST_ASSERT( result.name( 0 ) == "a" );
      TEST_ASSERT( result.name( 1 ) == "b" );
      TEST_ASSERT( result.name( 2 ) == "C" );

      TEST_ASSERT( result.index( "a" ) == 0 );
      TEST_ASSERT( result.index( "A" ) == 0 );
      TEST_ASSERT( result.index( "\"a\"" ) == 0 );
      TEST_THROWS( result.index( "\"A\"" ) );

      TEST_ASSERT( result.index( "b" ) == 1 );
      TEST_ASSERT( result.index( "B" ) == 1 );
      TEST_ASSERT( result.index( "\"b\"" ) == 1 );
      TEST_THROWS( result.index( "\"B\"" ) );

      TEST_THROWS( result.index( "c" ) );
      check_exception< std::out_of_range >( [ & ] { return result.index( "C" ); } );
      TEST_THROWS( result.index( "\"c\"" ) );
      TEST_ASSERT( result.index( "\"C\"" ) == 2 );
      TEST_ASSERT( result.find_column( "\"C\"" ) == 2 );
      TEST_ASSERT( !result.find_column( "C" ) );

      const auto empty = connection->execute( "SELECT 42 AS answer WHERE FALSE" );
      TEST_ASSERT( empty.find_column( "ANSWER" ) == 0 );
      TEST_ASSERT( empty.find_column( tao::pq::exact_name( "answer" ) ) == 0 );
      const tao::pq::exact_name upper( "ANSWER" );
      TEST_ASSERT( !empty.find_column( upper ) );
      check_exception< std::out_of_range >( [ & ] { return empty.index( upper ); } );
      const auto multiple = connection->execute( "SELECT 1 UNION ALL SELECT 2" );
      check_exception< tao::pq::result_error >( [ & ] { return empty.as< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return multiple.as< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return multiple.optional< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return connection->execute( "SELECT 42" ).as< std::pair< int, int > >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return connection->execute( "SELECT 1, 2" ).as< int >(); } );

      check_exception< tao::pq::conversion_error >( [ & ] { return connection->execute( "SELECT NULL" ).optional< int >(); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return connection->execute( "SELECT 'abc'" ).as< int >(); } );
      check_exception< tao::pq::invalid_text_representation >( [ & ] { return connection->execute( "SELECT 'abc'::integer" ); } );

      const auto invalid = connection->execute( "SELECT 'bad', NULL, '{bad}'" );
      check_row_errors( invalid[ 0 ] );
      {
         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT 'bad', NULL, '{bad}') TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         check_row_errors( reader.row() );
      }

      TEST_THROWS( connection->execute( "SELECT ''" ).as< char >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< char >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< signed char >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< signed char >() );
      TEST_THROWS( connection->execute( "SELECT -129" ).as< signed char >() );
      TEST_ASSERT( connection->execute( "SELECT -128" ).as< signed char >() == -128 );
      TEST_ASSERT( connection->execute( "SELECT 127" ).as< signed char >() == 127 );
      TEST_THROWS( connection->execute( "SELECT 128" ).as< signed char >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< unsigned char >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< unsigned char >() );
      TEST_ASSERT( connection->execute( "SELECT 255" ).as< unsigned char >() == 255 );
      TEST_THROWS( connection->execute( "SELECT 256" ).as< unsigned char >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< short >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< short >() );
      TEST_THROWS( connection->execute( "SELECT -32769" ).as< short >() );
      TEST_ASSERT( connection->execute( "SELECT -32768" ).as< short >() == -32768 );
      TEST_ASSERT( connection->execute( "SELECT 32767" ).as< short >() == 32767 );
      TEST_THROWS( connection->execute( "SELECT 32768" ).as< short >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< unsigned short >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< unsigned short >() );
      TEST_ASSERT( connection->execute( "SELECT 65535" ).as< unsigned short >() == 65535 );
      TEST_THROWS( connection->execute( "SELECT 65536" ).as< unsigned short >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< int >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< int >() );
      TEST_THROWS( connection->execute( "SELECT -2147483649" ).as< int >() );
      TEST_ASSERT( connection->execute( "SELECT -2147483648" ).as< int >() == -2147483648LL );
      TEST_ASSERT( connection->execute( "SELECT 2147483647" ).as< int >() == 2147483647 );
      TEST_THROWS( connection->execute( "SELECT 2147483648" ).as< int >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< unsigned >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< unsigned >() );
      TEST_ASSERT( connection->execute( "SELECT 4294967295" ).as< unsigned >() == 4294967295 );
      TEST_THROWS( connection->execute( "SELECT 4294967296" ).as< unsigned >() );

      TEST_THROWS( connection->execute( "SELECT '42 FOO'" ).as< unsigned >() );
      TEST_THROWS( connection->execute( "SELECT '42BAR'" ).as< unsigned >() );

      int count = 0;
      for( const auto row : connection->execute( "SELECT 1 UNION ALL SELECT 2" ) ) {
         for( const auto field : row ) {
            TEST_ASSERT( field.as< int >() == ++count );
         }
      }
      TEST_ASSERT( count == 2 );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
