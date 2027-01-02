// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/parameter_types.hpp"
#include "utils/run.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <tao/pq.hpp>
#include <tao/pq/internal/config.hpp>

namespace
{
   using buffers = std::array< char[ 4 ], 1 >;

   struct buffer_row
   {
      unsigned id : 3;
      std::optional< buffers > names;
   };

   struct label_row
   {
      int id;
      char label[ 8 ];
   };
}  // namespace

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< buffer_row > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< label_row > = true;

namespace
{
   using namespace tao::pq;
   using namespace std::string_literals;
   using namespace std::string_view_literals;
   using example::bound_reference;
   using example::member_reference;

   void check_invalid( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::invalid_argument& e ) {
         TEST_ASSERT( !std::string_view( e.what() ).contains( "secret" ) );
      }
   }

   void check_sql( connection& conn )
   {
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      logger->connection.send_prepare.before = []( const auto&... ) { TEST_FAILED; };
      conn.set_log_handler( logger );

      const char* missing = nullptr;
      const char padded[ 16 ] = "SELECT 1";
      const char unterminated[] = { 'S', 'Q', 'L' };
      char buffer[] = { 'S', 'Q', 'L' };
      check_invalid( [ & ] { (void)conn.parameter_status( missing ); } );
      check_invalid( [ & ] { (void)conn.ssl_attribute( missing ); } );
      check_invalid( [ & ] { (void)conn.parameter_status( unterminated ); } );
      check_invalid( [ & ] { (void)conn.ssl_attribute( unterminated ); } );
      check_invalid( [ & ] { (void)conn.parameter_status( "secret\0ignored"sv ); } );
      check_invalid( [ & ] { (void)conn.ssl_attribute( "secret\0ignored"sv ); } );
      TEST_ASSERT( conn.parameter_status( "client_encoding!"sv.substr( 0, 15 ) ) == "UTF8" );
      check_invalid( [ & ] { conn.execute( missing ); } );
      check_invalid( [ & ] { conn.execute( padded ); } );
      check_invalid( [ & ] { conn.execute( unterminated ); } );
      check_invalid( [ & ] { conn.execute( buffer ); } );
      check_invalid( [ & ] { conn.execute( "SELECT 1\0" ); } );
      check_invalid( [ & ] { conn.execute( "SELECT 1\0ignored", 42 ); } );
      check_invalid( [ & ] { conn.prepare( "lookup", "SELECT 1\0ignored"s ); } );
      check_invalid( [ & ] { conn.prepare( "lookup", missing ); } );
      check_invalid( [ & ] { conn.prepare( "lookup", buffer ); } );

      const auto sql = "SELECT 1\0ignored"s;
      {
         const auto tr = conn.direct();
         check_invalid( [ & ] { tr->execute( sql ); } );
         check_invalid( [ & ] { tr->send( sql ); } );
         bool converted = false;
         check_invalid( [ & ] { tr->send( sql, example::conversion_probe{ converted } ); } );
         TEST_ASSERT( !converted );
         check_invalid( [ & ] { const table_reader reader( tr, sql ); } );
         check_invalid( [ & ] { const table_writer writer( tr, sql ); } );
         check_invalid( [ & ] { std::ignore = table_reader::start( tr, sql ); } );
         check_invalid( [ & ] { std::ignore = table_writer::start( tr, sql ); } );
      }
      {
         const auto pl = conn.pipeline();
         check_invalid( [ & ] { pl->send( sql ); } );
         pl->finish();
      }
      conn.reset_log_handler();
      TEST_ASSERT( conn.is_idle() );

      char query[ 64 ] = "SELECT 42";
      query[ 12 ] = 'x';  // Unused buffer capacity.
      TEST_ASSERT( conn.execute( query ).as< int >() == 42 );
      const auto lookup = conn.prepare( "lookup", query );
      TEST_ASSERT( conn.execute( lookup ).as< int >() == 42 );
      const char* pointer = "SELECT 43\0ignored";
      TEST_ASSERT( conn.execute( pointer ).as< int >() == 43 );
      TEST_ASSERT( conn.execute( std::string( "SELECT 44" ) ).as< int >() == 44 );
   }

   void check_identifiers( connection& conn )
   {
      const char* missing = nullptr;
      const char data[] = { 'a', '.', 'b' };
      check_invalid( [ & ] { (void)conn.quote_identifier( missing ); } );
      check_invalid( [ & ] { (void)conn.quote_identifier( data ); } );
      check_invalid( [ & ] { (void)conn.quote_identifier( "" ); } );
      check_invalid( [ & ] { (void)conn.quote_identifier( "secret", "", "column" ); } );
      check_invalid( [ & ] { (void)conn.quote_identifier( "secret\0ignored" ); } );
      check_invalid( [ & ] { (void)conn.quote_identifier( "schema", "secret\0ignored"sv ); } );
      check_invalid( [ & ] { (void)conn.quote_identifier( "schema", std::string( 62, 'x' ) + "\xc3\xa9" ); } );
      try {
         (void)conn.quote_identifier( "schema", "\xc3" );  // Incomplete UTF-8 sequence.
         TEST_FAILED;
      }
      catch( const error& ) {
      }

      char buffer[ 16 ] = "select";
      TEST_ASSERT( conn.quote_identifier( buffer ) == R"("select")" );
      TEST_ASSERT( conn.quote_identifier( std::string_view( data, sizeof( data ) ) ) == R"("a.b")" );
      TEST_ASSERT( conn.quote_identifier( "a", "b", "*" ) == R"("a"."b"."*")" );
      TEST_ASSERT( conn.quote_identifier( R"("users")" ) == R"("""users""")" );
      const auto limit = std::string( 61, 'x' ) + "\xc3\xa9";
      TEST_ASSERT( conn.quote_identifier( limit, limit ) == ( '"' + limit + "\".\"" + limit + '"' ) );
      TEST_ASSERT( conn.quote_identifier( std::string( 63, '"' ) ) == std::string( 128, '"' ) );

      std::string name = "Mixed Case";
      const auto quoted = conn.quote_identifier( name, std::string_view( name ), std::move( name ) );
      TEST_ASSERT( name == "Mixed Case" );
      TEST_ASSERT( quoted == R"("Mixed Case"."Mixed Case"."Mixed Case")" );

      const auto tr = conn.transaction();
      tr->execute( R"(CREATE TEMP TABLE "a.b" ("Some ""Name""" integer))" );
      const auto table = conn.quote_identifier( "pg_temp", "a.b" );
      const auto column = conn.quote_identifier( R"(Some "Name")" );
      tr->execute( std::format( "INSERT INTO {} ({}) VALUES ($1)", table, column ), 42 );
      TEST_ASSERT( tr->execute( std::format( "SELECT {} FROM {}", column, table ) ).as< int >() == 42 );
      tr->rollback();
   }

   void check_views( connection& conn )
   {
      const char sql[] = { 'S', 'E', 'L', 'E', 'C', 'T', ' ', '4', '2' };
      TEST_ASSERT( conn.execute( std::string_view( sql, sizeof( sql ) ) ).as< int >() == 42 );
      const auto query = "SELECT 42 AS answer; SELECT 0"sv.substr( 0, 19 );
      const auto id = conn.prepare( std::string_view( "lookup_view_suffix"s ).substr( 0, 11 ), query );
      TEST_ASSERT( id.name() == "lookup_view" );
      const auto result = conn.execute( id );
      const auto column = "answer_suffix"sv.substr( 0, 6 );
      TEST_ASSERT( result.find_column( column ) == 0 );
      TEST_ASSERT( result.index( column ) == 0 );
      TEST_ASSERT( result.at( 0 )[ column ].as< int >() == 42 );
      conn.deallocate( id );

      check_invalid( [ & ] { conn.execute( "\0SELECT 1"sv ); } );
      check_invalid( [ & ] { conn.execute( "SELECT 1\0"sv ); } );
      check_invalid( [ & ] { conn.prepare( "invalid", "SELECT 1\0ignored"sv ); } );
      check_invalid( [ & ] { std::ignore = result.index( "answer\0ignored"sv ); } );
      check_invalid( [ & ] { std::ignore = conn.password( "secret\0ignored"sv, "user" ); } );
      TEST_ASSERT( conn.password( "password"sv, "user"sv, "scram-sha-256!"sv.substr( 0, 13 ) ).starts_with( "SCRAM-SHA-256$" ) );

      const auto tr = conn.direct();
      bool converted = false;
      check_invalid( [ & ] { tr->send( "SELECT $1\0ignored"sv, example::conversion_probe{ converted } ); } );
      TEST_ASSERT( !converted );
      check_invalid( [ & ] { const table_reader reader( tr, "COPY bad\0"sv ); } );
      check_invalid( [ & ] { const table_writer writer( tr, "COPY bad\0"sv ); } );
      const auto selected = tr->execute( query );
      TEST_ASSERT( selected.at( 0 ).at( column ).as< int >() == 42 );
      tr->send( std::string_view( "SELECT $1::integer + 1"s ), 41 );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );
   }

   void check_pool_views( const std::string_view info )
   {
      std::string sql = "SELECT 42";
      std::string settings( info );
      const auto pool = connection_pool::create( static_cast< std::string&& >( settings ), { .initialize = [ & ]( connection& ) { sql.back() = '3'; } } );
      TEST_ASSERT( settings == info );
      settings = "taopq_unknown_option=1";
      const auto storage = std::string( info ) + " taopq_unknown_option=1";
      const auto prefix = std::string_view( storage ).substr( 0, info.size() );
      TEST_ASSERT( connection_pool::create( prefix )->execute( "SELECT 42" ).as< int >() == 42 );

      // Validation and copying precede checkout, even for an already terminated view.
      TEST_ASSERT( pool->execute( std::string_view( sql ) ).as< int >() == 42 );
      TEST_ASSERT( sql == "SELECT 43" );
      TEST_ASSERT( pool->execute( std::string_view( sql ) ).as< int >() == 43 );
   }

   void check_copy_views( connection& conn )
   {
      const auto tr = conn.direct();
      tr->execute( "CREATE TEMP TABLE view_copy (value integer)" );
      {
         table_writer writer( tr, std::string_view( "COPY view_copy FROM STDIN"s ) );
         writer.insert( 42 );
         TEST_ASSERT( writer.finish() == 1 );
      }
      {
         std::string sql = "COPY view_copy TO STDOUT";
         const auto length = sql.size();
         sql += " invalid suffix";
         table_reader reader( tr, std::string_view( sql.data(), length ) );
         sql.clear();
         TEST_ASSERT( reader.as_container< std::vector< int > >() == std::vector< int >{ 42 } );
      }
   }

   void check_forwarding( connection& conn )
   {
      const auto forward_query = [ & ]< statement_type S >( S&& sql ) {
         return conn.execute( std::forward< S >( sql ) );
      };
      const auto const_query = [ & ]( const auto& sql ) {
         return conn.execute( sql );
      };

      char buffer[ 32 ] = "SELECT 42";
      TEST_ASSERT( forward_query( buffer ).as< int >() == 42 );
      check_invalid( [ & ] { const_query( buffer ); } );
      check_invalid( [ & ] { forward_query( std::as_const( buffer ) ); } );
      check_invalid( [ & ] { forward_query( "SELECT 42\0ignored" ); } );
      TEST_ASSERT( const_query( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( forward_query( std::string( buffer, sizeof( "SELECT 42" ) - 1 ) ).as< int >() == 42 );
      TEST_ASSERT( forward_query( conn.prepare( "forwarded", "SELECT 42" ) ).as< int >() == 42 );
   }

   template< template< typename > typename Text >
   void check_adapted_text( connection& conn )
   {
      const auto sql = "SELECT $1::text";
      const char valid[] = "abc";
      char buffer[ 8 ] = "abc";
      const char unterminated[] = { 'a', 'b', 'c' };
      char incomplete[] = { 'a', 'b', 'c' };
      const char* missing = nullptr;

      TEST_ASSERT( conn.execute( sql, Text{ valid } ).template as< std::string >() == "abc" );
      TEST_ASSERT( conn.execute( sql, Text{ missing } ).is_null( 0, 0 ) );
      check_invalid( [ & ] { conn.execute( sql, Text{ "abc\0secret" } ); } );
      check_invalid( [ & ] { conn.execute( sql, Text{ std::as_const( buffer ) } ); } );
      check_invalid( [ & ] { conn.execute( sql, Text{ unterminated } ); } );

      parameter params( Text{ buffer } );
      buffer[ 0 ] = 'x';
      check_invalid( [ & ] { params.bind( Text{ incomplete } ); } );
      check_invalid( [ & ] { params.reset( Text{ "bad\0text" } ); } );
      TEST_ASSERT( ( params.size() == 1 ) && ( conn.execute( sql, params ).as< std::string >() == "abc" ) );
   }

   void check_character_parameters( connection& conn )
   {
      check_adapted_text< member_reference >( conn );
      check_adapted_text< bound_reference >( conn );
      const auto sql = "SELECT $1::text";
      const auto id = conn.prepare( "character_parameter", sql );
      const char padded[ 8 ] = "abc";
      const char unterminated[] = { 'a', 'b', 'c' };
      char incomplete[] = { 'a', 'b', 'c' };
      char buffer[ 16 ] = "abc";
      char trailing[] = "abc\0ignored";
      const char* pointer = "abc\0ignored";
      char* missing = nullptr;

      const auto tr = conn.transaction();
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      logger->connection.send_query_prepared.before = []( const auto&... ) { TEST_FAILED; };
      conn.set_log_handler( logger );
      check_invalid( [ & ] { tr->execute( sql, "\0" ); } );
      check_invalid( [ & ] { tr->execute( sql, "abc\0" ); } );
      check_invalid( [ & ] { tr->execute( id, "abc\0secret" ); } );
      check_invalid( [ & ] { tr->execute( id, padded ); } );
      check_invalid( [ & ] { tr->execute( sql, unterminated ); } );
      check_invalid( [ & ] { tr->send( id, incomplete ); } );
      check_invalid( [ & ] { tr->execute( sql, std::as_const( buffer ) ); } );
      check_invalid( [ & ] { tr->execute( sql, std::tie( padded ) ); } );
      check_invalid( [ & ] { tr->execute( sql, std::pair< int, decltype( incomplete )& >( 1, incomplete ) ); } );
      conn.reset_log_handler();

      TEST_ASSERT( tr->execute( sql, pointer ).as< std::string >() == "abc" );
      TEST_ASSERT( tr->execute( id, buffer ).as< std::string >() == "abc" );
      TEST_ASSERT( tr->execute( sql, trailing ).as< std::string >() == "abc" );
      TEST_ASSERT( tr->execute( sql, std::string_view( unterminated, 3 ) ).as< std::string >() == "abc" );
      TEST_ASSERT( tr->execute( id, missing ).is_null( 0, 0 ) );
      char empty[ 8 ] = {};
      TEST_ASSERT( tr->execute( sql, empty ).as< std::string >().empty() );

      parameter params( buffer );
      check_invalid( [ & ] { params.bind( incomplete ); } );
      check_invalid( [ & ] { params.reset( buffer, "abc\0secret" ); } );
      check_invalid( [ & ] { params.bind( std::tie( unterminated ) ); } );
      TEST_ASSERT( tr->execute( "SELECT $1::text = $2::text", params, buffer ).as< bool >() );
      params.bind( std::tie( buffer, missing ) );
      buffer[ 0 ] = 'x';
      TEST_ASSERT( tr->execute( "SELECT $1::text = 'abc' AND $2::text = 'abc' AND $3::text IS NULL", params ).as< bool >() );

      const auto pipeline = tr->pipeline();
      check_invalid( [ & ] { pipeline->send( id, "abc\0secret" ); } );
      pipeline->send( id, buffer );
      pipeline->sync();
      TEST_ASSERT( pipeline->get_result().as< std::string >() == "xbc" );
      pipeline->consume_sync();
      pipeline->finish();

      tr->execute( "CREATE TEMP TABLE character_copy (value text)" );
      table_writer writer( tr, "COPY character_copy FROM STDIN" );
      check_invalid( [ & ] { writer.insert( incomplete ); } );
      check_invalid( [ & ] { writer.insert( "abc\0secret" ); } );
      check_invalid( [ & ] { writer.insert( member_reference{ padded } ); } );
      check_invalid( [ & ] { writer.insert( bound_reference{ incomplete } ); } );
      writer.insert( trailing );
      writer.insert( bound_reference{ trailing } );
      TEST_ASSERT( writer.finish() == 2 );
      TEST_ASSERT( tr->execute( "SELECT value FROM character_copy" ).as_container< std::vector< std::string > >() == std::vector< std::string >{ "abc", "abc" } );
      tr->rollback();
   }

   void check_composite_buffers( connection& conn )
   {
      const auto tr = conn.transaction();
      const buffers names{ { { 'a', 'b', '\0', 'x' } } };
      std::optional< buffers > opt( names );
      std::tuple< buffers > tuple( names );
      std::pair< int, buffers > pair( 1, names );
      buffer_row row{ 1, opt };
      const auto sql = "SELECT $1::integer = 1 AND ($2::text[])[1] = 'ab'";
      TEST_ASSERT( tr->execute( sql, 1, opt ).as< bool >() );
      TEST_ASSERT( tr->execute( sql, 1, tuple ).as< bool >() );
      TEST_ASSERT( tr->execute( sql, pair ).as< bool >() );
      TEST_ASSERT( tr->execute( sql, row ).as< bool >() );
      check_invalid( [ & ] { tr->execute( sql, 1, std::as_const( opt ) ); } );
      check_invalid( [ & ] { tr->execute( sql, std::as_const( row ) ); } );

      parameter params( 1 );
      TEST_ASSERT( tr->execute( sql, params, tuple ).as< bool >() );
      params.bind( std::optional< buffers >( names ) );
      check_invalid( [ & ] { params.bind( std::as_const( pair ) ); } );
      TEST_ASSERT( tr->execute( sql, params ).as< bool >() );
      std::array rows{ row };
      params.reset();
      params.bind_range( rows );
      rows[ 0 ].names->front()[ 0 ] = 'z';
      check_invalid( [ & ] { params.bind_range( std::as_const( rows ) ); } );
      TEST_ASSERT( tr->execute( sql, params ).as< bool >() );

      tr->execute( "CREATE TEMP TABLE buffer_copy (id integer, names text[])" );
      table_writer writer( tr, "COPY buffer_copy FROM STDIN" );
      check_invalid( [ & ] { writer.insert( std::as_const( row ) ); } );
      writer.insert( row );
      row.names->front()[ 2 ] = 'c';
      check_invalid( [ & ] { writer.insert( row ); } );
      row.names.reset();
      writer.insert( row );
      TEST_ASSERT( writer.finish() == 2 );
      TEST_ASSERT( tr->execute( "SELECT count(*) = 2 AND count(names) = 1 AND min(names[1]) = 'ab' FROM buffer_copy WHERE id = 1" ).as< bool >() );
      tr->rollback();
   }

   void check_aggregate_buffer( connection& conn )
   {
      const auto tr = conn.transaction();
      const auto sql = "SELECT $1::integer = 42 AND $2::text = 'abc'";
      label_row row{ 42, "abc" };
      row.label[ 7 ] = 'x';
      TEST_ASSERT( tr->execute( sql, row ).as< bool >() );
      check_invalid( [ & ] { tr->execute( sql, std::as_const( row ) ); } );

      parameter params( row );
      row.label[ 0 ] = 'z';
      check_invalid( [ & ] { params.reset( std::as_const( row ) ); } );
      TEST_ASSERT( tr->execute( sql, params ).as< bool >() );

      tr->execute( "CREATE TEMP TABLE label_copy (id integer, label text)" );
      table_writer writer( tr, "COPY label_copy FROM STDIN" );
      check_invalid( [ & ] { writer.insert( label_row{ 1, { 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h' } } ); } );
      writer.insert( row );
      TEST_ASSERT( writer.finish() == 1 );
      TEST_ASSERT( tr->execute( "SELECT id = 42 AND label = 'zbc' FROM label_copy" ).as< bool >() );
      tr->rollback();
   }

   void check_prepared_names( connection& conn )
   {
      char buffer[ 16 ] = "prefix";
      const auto id = conn.prepare( buffer, "SELECT 42" );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_prepare.before = []( const auto&... ) { TEST_FAILED; };
      logger->connection.send_describe_prepared.before = []( const auto&... ) { TEST_FAILED; };
      logger->connection.send_close_prepared.before = []( const auto&... ) { TEST_FAILED; };
      conn.set_log_handler( logger );

      const auto reject = [ & ]( auto&& name ) {
         if constexpr( text_type< decltype( name ) > ) {
            check_invalid( [ & ] { conn.prepare( name, "SELECT 0" ); } );
         }
         check_invalid( [ & ] { (void)conn.describe( name ); } );
         check_invalid( [ & ] { conn.deallocate( name ); } );
         check_invalid( [ & ] { (void)conn.describe_start( name ); } );
         check_invalid( [ & ] { (void)conn.deallocate_start( name ); } );
      };
      reject( "prefix\0suffix" );
      reject( "" );
      const auto embedded = "prefix\0suffix"s;
      reject( embedded );
      const char* missing = nullptr;
      reject( missing );
      char unterminated[] = { 'a', 'b' };
      reject( unterminated );
      reject( std::string_view( embedded ) );
      reject( std::string_view{} );

      auto source = id;
      const auto moved = static_cast< prepared&& >( source );
      // A moved-from string is valid but need not be empty.
      if( source.name().empty() ) {
         check_invalid( [ & ] { conn.execute( source ); } );
         reject( source );

         // Name validation precedes protocol access and leaves the pending query intact.
         auto pending = conn.execute_start( moved );
         reject( source );
         TEST_ASSERT( internal::complete_attempt( pending ).as< int >() == 42 );
      }

      conn.reset_log_handler();
      const auto spaced = conn.prepare( "prefix ", "SELECT 23" );
      TEST_ASSERT( conn.execute( spaced ).as< int >() == 23 );
      conn.deallocate( "prefix " );
      TEST_ASSERT( conn.describe( std::string_view( "prefix_suffix", 6 ) ).columns() == 1 );
      TEST_ASSERT( conn.describe( buffer ).columns() == 1 );
      TEST_ASSERT( internal::complete_attempt( conn.describe_start( buffer ) ).columns() == 1 );
      TEST_ASSERT( conn.execute( moved ).as< int >() == 42 );
      conn.deallocate( buffer );
      const auto replacement = conn.prepare( std::string( "prefix" ), "SELECT 17" );
      TEST_ASSERT( conn.execute( replacement ).as< int >() == 17 );
      internal::complete_attempt( conn.deallocate_start( buffer ) );
      conn.prepare( buffer, "SELECT 18" );
      conn.deallocate( std::string_view( "prefix_suffix", 6 ) );
   }

   void check_aliased_prepare( connection& conn )
   {
      const auto check = [ & ]( const prepared& id, const std::string_view expected_name ) {
         TEST_ASSERT( id.name() == expected_name );
         const auto result = conn.execute( "SELECT statement FROM pg_prepared_statements WHERE name = $1", id.name() );
         TEST_ASSERT( result.as< std::string >() == "SELECT" );
         conn.deallocate( id );
      };

      std::string text = "SELECT";
      check( conn.prepare( std::move( text ), text ), "SELECT" );

      text = "prefix_SELECT";
      const char* sql = text.c_str() + "prefix_"sv.size();
      check( conn.prepare( std::move( text ), sql ), "prefix_SELECT" );

      text = "SELECT";
      auto attempt = conn.prepare_start( static_cast< std::string&& >( text ), text );
      TEST_ASSERT( text == "SELECT" );
      text.clear();
      check( internal::complete_attempt( attempt ), "SELECT" );

      check( internal::complete_attempt( conn.prepare_start( "partial", "SELECT invalid"sv.substr( 0, 6 ) ) ), "partial" );
   }

   void check_pipeline( connection& conn )
   {
      conn.prepare( "add_one", "SELECT $1::integer + 1" );
      const auto pl = conn.pipeline();
      std::vector< std::string > logged;
      const auto logger = std::make_shared< tao::pq::log >();
      const auto capture = [ & ]( const auto&, const char* text, const auto&... ) {
         logged.emplace_back( text );
      };
      logger->connection.send_query.before = capture;
      logger->connection.send_query_prepared.before = capture;
      conn.set_log_handler( logger );

      char sql[ 64 ] = "SELECT $1::integer + $2::integer";
      const parameter params( 40 );
      pl->send( sql, params, 1 );
      sql[ 0 ] = '\0';  // The buffer can be reused before sync or result retrieval.
      pl->send( prepared( "add_one" ), 41 );
      pl->send( std::string( "SELECT 43" ) );
      {
         std::string source = "SELECT $1::integer + 1; SELECT 0";
         pl->send( std::string_view( source ).substr( 0, source.find( ';' ) ), 43 );
         source.clear();
      }
      conn.reset_log_handler();
      TEST_ASSERT( logged == std::vector< std::string >{ "SELECT $1::integer + $2::integer", "add_one", "SELECT 43", "SELECT $1::integer + 1" } );
      pl->sync();
      TEST_ASSERT( pl->get_result().as< int >() == 41 );
      TEST_ASSERT( pl->get_result().as< int >() == 42 );
      TEST_ASSERT( pl->get_result().as< int >() == 43 );
      TEST_ASSERT( pl->get_result().as< int >() == 44 );
      pl->consume_sync();
      pl->finish();
   }

   void check_channels( connection& conn )
   {
      const auto channel = "Mixed \"case\" "s + std::string( 50, 'x' );
      TEST_ASSERT( channel.size() == 63 );
      int calls = 0;
      conn.set_notification_handler( channel, [ & ]( const auto& ) { ++calls; } );
      conn.listen( channel );
      const auto original = conn.notification_handler( channel );
      TEST_ASSERT( original );

      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      conn.set_log_handler( logger );
      conn.set_notification_handler( "secret", []( const auto& ) { TEST_FAILED; } );
      const auto prefix = conn.notification_handler( "secret" );
      TEST_ASSERT( prefix );
      const auto reject = [ & ]( auto&& name ) {
         const auto handler = []( const auto& ) { TEST_FAILED; };
         check_invalid( [ & ] { conn.listen( name ); } );
         check_invalid( [ & ] { conn.unlisten( name ); } );
         check_invalid( [ & ] { conn.notify( name ); } );
         check_invalid( [ & ] { conn.notify( name, "payload" ); } );
         check_invalid( [ & ] { conn.set_notification_handler( name, handler ); } );
         check_invalid( [ & ] { conn.set_notification_handler( name, {} ); } );
         check_invalid( [ & ] { conn.set_notification_handler( name, original ); } );
         check_invalid( [ & ] { conn.set_notification_handler( name, conn.notification_handler() ); } );
         TEST_ASSERT( !conn.notification_handler( name ) );
         conn.reset_notification_handler( name );
         TEST_ASSERT( conn.notification_handler( channel ) == original );
         TEST_ASSERT( conn.notification_handler( "secret" ) == prefix );
      };
      const auto reject_text = [ & ]( auto&& text ) {
         reject( text );
         check_invalid( [ & ] { conn.notify( channel, text ); } );
      };
      const char* missing = nullptr;
      char unterminated[] = { 'x', 'y' };
      const char padded[ 12 ] = "secret";
      reject_text( missing );
      reject_text( unterminated );
      reject_text( padded );
      reject_text( "secret\0ignored" );
      reject_text( "secret\0ignored"s );
      reject_text( "secret\0ignored"sv );
      reject( std::string_view{} );
      reject( channel + "x" );
      conn.reset_log_handler();

      conn.notify( channel );
      conn.notify( channel, "payload" );
      TEST_ASSERT( calls == 2 );
      conn.unlisten( channel );
      conn.reset_notification_handler( channel );
      conn.reset_notification_handler( "secret" );

      char buffer[ 32 ] = "taopq_buffer";
      char payload[ 16 ] = "data";
      std::vector< std::string > received;
      conn.set_notification_handler( buffer, [ & ]( const auto& n ) { received.emplace_back( n.payload() ); } );
      conn.listen( buffer );
      TEST_ASSERT( conn.notification_handler( buffer ) );
      const auto view = "taopq_buffer!"sv.substr( 0, 12 );
      conn.notify( view, payload );
      conn.notify( buffer, std::string_view( unterminated, sizeof( unterminated ) ) );
      conn.notify( "taopq_buffer"s, std::string_view{} );
      const char* pointer = "taopq_buffer\0ignored";
      conn.notify( pointer, "temporary"s );
      TEST_ASSERT( received == std::vector< std::string >{ "data", "xy", "", "temporary" } );
      conn.unlisten( view );
      conn.reset_notification_handler( buffer );
      TEST_ASSERT( !conn.notification_handler( pointer ) );
   }

   void check_text_lengths( connection& conn )
   {
      // Ignoring the length gives 12345. Binary int4 would interpret the four ASCII bytes as an integer.
      constexpr auto view = "12345"sv.substr( 0, 4 );
      const auto sql = "SELECT $1::int4 = 1234 AND $2::text = 'abc' AND $3::text = 'xy' AND $4::text = 'z'"
                       " AND $5::text = 'full' AND $6::text = '' AND $7::text = '' AND $8::text IS NULL"
                       " AND $9::bool AND $10::text = 'q' AND $11::int4 = -42 AND $12::oid = 23 AND $13::float8 = 1.5"
                       " AND $14::bytea = decode('4100','hex') AND $15::date = DATE '2026-01-02'"
                       " AND $16::oid[] = ARRAY[23,25]::oid[] AND $17::oid[] = $16 AND $18::text = '1234'";
      const binary bytes{ std::byte{ 0x41 }, std::byte{ 0 } };
      const auto day = std::chrono::year{ 2026 } / 1 / 2;
      const std::vector< oid > oids{ oid::int4, oid::text };
      const auto stored = as_array( oids );
      bool explicit_lengths = TAOPQ_USE_EXPLICIT_TEXT_LENGTHS;
      const auto statement = conn.prepare( "text_lengths", sql );
      const auto logger = std::make_shared< tao::pq::log >();
      int calls = 0;
      const auto inspect = [ & ]( const int count, const char* const values[], const int lengths[], const int formats[] ) {
         constexpr int sizes[] = { 4, 3, 2, 1, 4, 0, 0, 0, 4, 1, 3, 2, 3, 6, 10, 7, 7 };
         TEST_ASSERT( count == 18 );
         for( int i = 0; i < 17; ++i ) {
            TEST_ASSERT( formats[ i ] == ( explicit_lengths ? 0x10000 : 0 ) );
            TEST_ASSERT( lengths[ i ] == ( explicit_lengths ? sizes[ i ] : 0 ) );
         }
         if( explicit_lengths ) {
            TEST_ASSERT( values[ 0 ] == view.data() );
         }
         TEST_ASSERT( values[ 5 ] && values[ 6 ] && !values[ 7 ] );
         TEST_ASSERT( ( formats[ 17 ] == 0 ) && ( lengths[ 17 ] == 0 ) );
         ++calls;
      };
      logger->connection.send_query.before = [ & ]( const auto&, const char*, int n, const Oid types[], const auto* values, const int* lengths, const int* formats ) {
         TEST_ASSERT( types[ 11 ] == std::to_underlying( oid::oid ) );
         TEST_ASSERT( types[ 13 ] == std::to_underlying( oid::bytea ) );
         TEST_ASSERT( types[ 14 ] == std::to_underlying( oid::date ) );
         TEST_ASSERT( types[ 15 ] == std::to_underlying( oid::oid_array ) );
         TEST_ASSERT( types[ 16 ] == types[ 15 ] );
         inspect( n, values, lengths, formats );
      };
      logger->connection.send_query_prepared.before = [ & ]( const auto&, const char*, int n, const auto* values, const int* lengths, const int* formats ) {
         inspect( n, values, lengths, formats );
      };
      conn.set_log_handler( logger );
      char buffer[ 8 ] = "xy";
      const char* pointer = "z";
      char* missing = nullptr;
      const auto check = [ & ]( const auto& query, const auto&... extra ) {
         const auto result = conn.execute( query, view, "abc"s, buffer, pointer, "full", view.substr( 0, 0 ), std::string_view{}, missing, true, 'q', -42, oid::int4, 1.5, bytes, day, oids, stored, std::optional{ view }, extra... );
         TEST_ASSERT( result.template as< bool >() );
      };
      check( sql );
      check( statement );
      explicit_lengths = false;
      check( sql, parameter{} );
      conn.reset_log_handler();
      TEST_ASSERT( calls == 3 );
   }

   void check_names( connection& conn )
   {
      const auto result = conn.execute( "SELECT 42 AS answer" );
      const auto row = result.at( 0 );
      const auto name = "answer\0ignored"s;
      char* missing = nullptr;
      check_invalid( [ & ] { std::ignore = exact_name( name ); } );
      check_invalid( [ & ] { std::ignore = exact_name( missing ); } );
      check_invalid( [] { std::ignore = exact_name( "answer\0ignored" ); } );
      check_invalid( [ & ] { std::ignore = result.find_column( name ); } );
      check_invalid( [ & ] { std::ignore = row.find_column( missing ); } );
      check_invalid( [ & ] { std::ignore = result.index( name ); } );
      check_invalid( [ & ] { std::ignore = row.index( missing ); } );
      check_invalid( [ & ] { std::ignore = row.at( "answer\0ignored" ); } );
      check_invalid( [ & ] { std::ignore = row[ name ]; } );
      char buffer[ 16 ] = "answer";
      TEST_ASSERT( result.index( buffer ) == 0 );
      TEST_ASSERT( row.index( std::string( "answer" ) ) == 0 );
      TEST_ASSERT( row.at( buffer ).as< int >() == 42 );
      TEST_ASSERT( row[ buffer ].as< int >() == 42 );
      TEST_ASSERT( row.at( 0 ).as< int >() == 42 );
      TEST_ASSERT( row[ 0 ].as< int >() == 42 );
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto pool = connection_pool::create( info, { .initialize = []( connection& ) { TEST_FAILED; } } );
      check_invalid( [ & ] { pool->execute( "SELECT 1\0ignored"s ); } );
      check_invalid( [ & ] { pool->execute( "SELECT 1\0ignored"sv ); } );
      TEST_ASSERT( pool->statistics().total() == 0 );
      check_pool_views( info );

      const auto conn = connection::create( info );
      check_sql( *conn );
      check_identifiers( *conn );
      check_views( *conn );
      check_copy_views( *conn );
      check_forwarding( *conn );
      check_character_parameters( *conn );
      check_composite_buffers( *conn );
      check_aggregate_buffer( *conn );
      check_prepared_names( *conn );
      check_aliased_prepare( *conn );
      check_pipeline( *conn );
      check_text_lengths( *conn );
      check_names( *conn );
      check_channels( *conn );
      char user[ 16 ] = "user";
      const char* algorithm = "scram-sha-256";
      TEST_ASSERT( conn->password( std::string( "password" ), user ).starts_with( "SCRAM-SHA-256$" ) );
      TEST_ASSERT( conn->password( "password", user, algorithm ).starts_with( "SCRAM-SHA-256$" ) );

      const auto invalid = "secret\0ignored"s;
      check_invalid( [ & ] { std::ignore = conn->password( invalid, "user" ); } );
      check_invalid( [ & ] { std::ignore = conn->password( "password", invalid ); } );
      check_invalid( [ & ] { std::ignore = conn->password( "password", "user", invalid ); } );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
