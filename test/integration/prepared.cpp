// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq::literals;

   void check_name_ownership( tao::pq::connection& conn )
   {
      using tao::pq::prepared;
      static_assert( std::same_as< decltype( std::declval< prepared& >().name() ), const std::string& > );
      static_assert( std::same_as< decltype( std::declval< const prepared& >().name() ), const std::string& > );
      static_assert( std::same_as< decltype( std::declval< prepared&& >().name() ), std::string > );
      static_assert( std::same_as< decltype( std::declval< const prepared&& >().name() ), std::string > );
      static_assert( noexcept( std::declval< prepared& >().name() ) );
      static_assert( noexcept( std::declval< const prepared& >().name() ) );
      static_assert( noexcept( std::declval< prepared&& >().name() ) );
      static_assert( !noexcept( std::declval< const prepared&& >().name() ) );

      const auto name = conn.prepare( "prepared_name_from_temporary", "SELECT 42" ).name();
      TEST_ASSERT( name == "prepared_name_from_temporary" );
      prepared id( name );
      const auto& borrowed = id.name();
      TEST_ASSERT( &borrowed == &std::as_const( id ).name() );
      const auto copied = std::move( std::as_const( id ) ).name();
      TEST_ASSERT( ( copied == name ) && ( &copied != &borrowed ) );
      TEST_ASSERT( conn.execute( id ).as< int >() == 42 );
      const auto moved = std::move( id ).name();
      TEST_ASSERT( ( moved == name ) && ( copied == name ) );
      conn.deallocate( moved );
   }

   void check_missing( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const tao::pq::invalid_sql_statement_name& e ) {
         TEST_ASSERT( e.sqlstate == "26000" );
      }
   }

   void check_parameter_bounds( const tao::pq::result& result, const std::size_t index )
   {
      try {
         (void)result.parameter_type( index );
         TEST_FAILED;
      }
      catch( const std::out_of_range& ) {
      }
   }

   void check_description( tao::pq::connection& conn )
   {
      using tao::pq::oid;
      conn.execute( "CREATE TEMP TABLE describe_items (id integer, label varchar(12))" );
      const auto id = conn.prepare( "inspect", "SELECT label, id + 1 AS next_id FROM describe_items WHERE id = $1 AND label = ANY($2::text[])" );
      const auto d = conn.describe( id );
      static_assert( noexcept( d.parameters() ) );
      TEST_ASSERT( d.status() == tao::pq::result_status::command_ok );
      TEST_ASSERT( d.empty() && ( d.size() == 0 ) && !d.has_rows_affected() );
      TEST_ASSERT( d.parameters() == 2 );
      TEST_ASSERT( d.parameter_type( 0 ) == oid::int4 );
      TEST_ASSERT( d.parameter_type( 1 ) == oid::text_array );
      check_parameter_bounds( d, 2 );
      check_parameter_bounds( d, std::numeric_limits< std::size_t >::max() );
      TEST_ASSERT( ( d.columns() == 2 ) && ( d.index( "next_id" ) == 1 ) );
      TEST_ASSERT( ( d.name( 0 ) == "label" ) && ( d.type( 0 ) == oid::varchar ) );
      TEST_ASSERT( d.type_modifier( 0 ) == 16 );
      TEST_ASSERT( d.table( 0 ) == static_cast< oid >( conn.execute( "SELECT 'describe_items'::regclass::oid" ).as< unsigned >() ) );
      TEST_ASSERT( d.table_column( 0 ) == 2 );
      TEST_ASSERT( ( d.type( 1 ) == oid::int4 ) && ( d.table( 1 ) == oid::invalid ) && ( d.table_column( 1 ) == 0 ) );
      const auto executed = conn.execute( id, 42, "{x}" );
      TEST_ASSERT( executed.parameters() == 0 );
      check_parameter_bounds( executed, 0 );

      const auto tr = conn.transaction();
      const auto child = tr->subtransaction();
      const auto insert = conn.prepare( "inspect_insert", "INSERT INTO describe_items VALUES ($1, $2)" );
      TEST_ASSERT( conn.describe( insert ).columns() == 0 );
      TEST_ASSERT( conn.describe( conn.prepare( "inspect_update", "UPDATE describe_items SET id = $1" ) ).columns() == 0 );
      TEST_ASSERT( conn.describe( conn.prepare( "inspect_delete", "DELETE FROM describe_items" ) ).columns() == 0 );
      const auto returning = conn.prepare( "inspect_returning", "INSERT INTO describe_items VALUES (1, 'one') RETURNING id" );
      const auto output = conn.describe( returning );
      TEST_ASSERT( ( output.parameters() == 0 ) && ( output.columns() == 1 ) && ( output.name( 0 ) == "id" ) );
      check_parameter_bounds( output, 0 );
      TEST_ASSERT( child->execute( "SELECT count(*) FROM describe_items" ).as< int >() == 0 );
      child->commit();
      tr->execute( "PREPARE inspect_custom(describe_items) AS SELECT $1" );
      const auto custom = conn.describe( "inspect_custom"_prepared );
      TEST_ASSERT( custom.parameters() == 1 );
      TEST_ASSERT( custom.parameter_type( 0 ) == static_cast< oid >( tr->execute( "SELECT 'describe_items'::regtype::oid" ).as< unsigned >() ) );
      tr->commit();

      conn.deallocate( id );
      check_missing( [ & ] { (void)conn.describe( id ); } );
      conn.prepare( id.name(), "SELECT $1::text AS replacement" );
      TEST_ASSERT( conn.describe( id ).parameter_type( 0 ) == oid::text );
      TEST_ASSERT( ( d.name( 0 ) == "label" ) && ( d.parameter_type( 0 ) == oid::int4 ) );
   }

   void check_description_lifetime( const std::string& info )
   {
      auto conn = tao::pq::connection::create( info );
      const auto first = conn->prepare( "describe_a", "SELECT $1::integer AS a" );
      const auto other = conn->prepare( "describe_b", "SELECT $1::text AS b" );
      auto name = first.name();
      auto id = first;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_describe_prepared.before = [ & ]( const auto&, const char* sent ) {
         // Text names are copied before invoking the logger.
         name.back() = 'b';
         TEST_ASSERT( sent == first.name() );
      };
      conn->set_log_handler( logger );
      TEST_ASSERT( conn->describe( name ).name( 0 ) == "a" );
      const auto description = conn->describe( id );
      id = other;
      TEST_ASSERT( description.name( 0 ) == "a" );
      conn->reset_log_handler();
      TEST_ASSERT( conn->describe( static_cast< std::string&& >( name ) ).name( 0 ) == "b" );
      TEST_ASSERT( name == other.name() );
      const auto snapshot = conn->describe( static_cast< tao::pq::prepared&& >( id ) );
      TEST_ASSERT( id.name() == other.name() );
      conn.reset();
      TEST_ASSERT( ( snapshot.name( 0 ) == "b" ) && ( snapshot.parameter_type( 0 ) == tao::pq::oid::text ) );
   }

   void check_description_timeout( const std::string& info )
   {
      const auto conn = tao::pq::connection::create( info );
      const auto id = conn->prepare( "timeout_test", "SELECT 1" );
      conn->set_poll_callback( []( auto, auto ) { return tao::pq::poll::status::timeout; } );
      try {
         (void)conn->describe( id );
         TEST_FAILED;
      }
      catch( const tao::pq::timeout_reached& ) {
         TEST_ASSERT( !conn->is_open() );
      }
   }

   void check_deallocate( tao::pq::connection& conn )
   {
      const auto target = conn.prepare( "close_a", "SELECT 1" );
      const auto other = conn.prepare( "close_b", "SELECT 2" );
      auto name = target.name();
      auto id = target;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_close_prepared.before = [ & ]( const auto&, const char* sent ) {
         TEST_ASSERT( sent == target.name() );
         name.back() = 'b';
      };

      conn.set_log_handler( logger );
      conn.deallocate( name );
      conn.reset_log_handler();
      TEST_ASSERT( name == other.name() );
      check_missing( [ & ] { conn.execute( target ); } );

      conn.prepare( target.name(), "SELECT 1" );
      conn.set_log_handler( logger );
      conn.deallocate( id );
      conn.reset_log_handler();
      TEST_ASSERT( id.name() == target.name() );
      check_missing( [ & ] { conn.execute( target ); } );
      TEST_ASSERT( conn.execute( other ).as< int >() == 2 );

      // Deallocation must leave both text and identifiers intact, even as rvalues.
      conn.deallocate( static_cast< std::string&& >( name ) );
      TEST_ASSERT( name == other.name() );
      check_missing( [ & ] { conn.execute( other ); } );
      id = other;
      conn.deallocate( static_cast< tao::pq::prepared&& >( id ) );
      TEST_ASSERT( id.name() == other.name() );
   }

   void check_text_parameters( tao::pq::connection& conn )
   {
      const auto sql = "SELECT $1::integer";
      const auto id = conn.prepare( "parse_integer", sql );
      const std::string_view digits( "1234suffix", 4 );
      const tao::pq::parameter params( digits );
      const auto check = [ & ]( const auto& statement ) {
         // Binary int4 would interpret the four ASCII bytes as 825373492.
         TEST_ASSERT( conn.execute( statement, "1234" ).template as< int >() == 1234 );
         TEST_ASSERT( conn.execute( statement, std::string( "1234" ) ).template as< int >() == 1234 );
         TEST_ASSERT( conn.execute( statement, digits ).template as< int >() == 1234 );
         TEST_ASSERT( conn.execute( statement, params ).template as< int >() == 1234 );
         TEST_ASSERT( conn.execute( statement, std::string( "42" ) ).template as< int >() == 42 );
         TEST_ASSERT( conn.execute( statement, std::string( "12345" ) ).template as< int >() == 12345 );
         try {
            conn.execute( statement, std::string( "abcd" ) );
            TEST_FAILED;
         }
         catch( const tao::pq::invalid_text_representation& e ) {
            TEST_ASSERT( e.sqlstate == "22P02" );
         }
      };
      check( sql );
      check( id );

      const auto mixed = conn.prepare( "parse_mixed", "SELECT NOT $1::boolean AND $2::boolean AND $3::jsonb = '1234'::jsonb AND $4::text = '' AND $5::text IS NULL" );
      const auto values = std::tuple( std::string( "0" ), std::optional< std::string_view >( "1" ), digits, std::string_view{}, std::optional< std::string >{} );
      TEST_ASSERT( conn.execute( mixed, values ).as< bool >() );
      TEST_ASSERT( conn.execute( mixed, tao::pq::parameter( values ) ).as< bool >() );

      const auto pipeline = conn.pipeline();
      pipeline->send( id, digits );
      pipeline->send( id, params );
      pipeline->sync();
      TEST_ASSERT( pipeline->get_result().as< int >() == 1234 );
      TEST_ASSERT( pipeline->get_result().as< int >() == 1234 );
      pipeline->consume_sync();
      pipeline->finish();
   }

   void check_binary_parameters( tao::pq::connection& conn )
   {
      using tao::pq::binary_parameter;
      tao::pq::binary bytes;
      for( unsigned i = 0; i < 256; ++i ) {
         bytes.push_back( static_cast< std::byte >( i ) );
      }
      const auto sql = "SELECT $1::bytea";
      const auto id = conn.prepare( "parse_bytea", sql );
      const tao::pq::binary_view view = bytes;
      const tao::pq::parameter params( view );
      tao::pq::parameter raw;
      {
         auto source = bytes;
         raw.bind( binary_parameter( source ) );
         source.front() = std::byte{ 42 };
      }
      TEST_ASSERT( conn.execute( "SELECT $1", binary_parameter( bytes ) ).type( 0 ) == tao::pq::oid::bytea );
      const auto check = [ & ]( const auto& statement ) {
         TEST_ASSERT( conn.execute( statement, bytes ).template as< tao::pq::binary >() == bytes );
         TEST_ASSERT( conn.execute( statement, view ).template as< tao::pq::binary >() == bytes );
         TEST_ASSERT( conn.execute( statement, params ).template as< tao::pq::binary >() == bytes );
         TEST_ASSERT( conn.execute( statement, binary_parameter( view ) ).template as< tao::pq::binary >() == bytes );
         TEST_ASSERT( conn.execute( statement, raw ).template as< tao::pq::binary >() == bytes );
         using nullable = std::optional< tao::pq::binary >;
         TEST_ASSERT( !conn.execute( statement, std::optional< binary_parameter >{} ).template as< nullable >() );
         TEST_ASSERT( conn.execute( statement, binary_parameter( tao::pq::binary_view{} ) ).template as< nullable >() == tao::pq::binary{} );
         TEST_ASSERT( !conn.execute( statement, nullable{} ).template as< nullable >() );
         TEST_ASSERT( conn.execute( statement, nullable( bytes ) ).template as< tao::pq::binary >() == bytes );
         TEST_ASSERT( conn.execute( statement, tao::pq::binary_view{} ).template as< nullable >() == tao::pq::binary{} );
      };
      check( sql );
      check( id );

      const auto text = conn.prepare( "bytea_as_text", "SELECT $1::text" );
      const auto digits = tao::pq::to_binary( "1234", 4 );
      TEST_ASSERT( conn.execute( text, digits ).as< std::string >() == "\\x31323334" );
      const auto reject = [ & ]( const auto& statement, const auto& value ) {
         try {
            conn.execute( statement, value );
            TEST_FAILED;
         }
         catch( const tao::pq::invalid_text_representation& e ) {
            TEST_ASSERT( e.sqlstate == "22P02" );
         }
      };
      // In binary format, PostgreSQL reads "0" as true and "1234" as 825373492.
      reject( conn.prepare( "bytea_as_bool", "SELECT $1::boolean" ), tao::pq::to_binary_view( "0", 1 ) );
      reject( conn.prepare( "bytea_as_int", "SELECT $1::integer" ), tao::pq::parameter( digits ) );

      const auto pipeline = conn.pipeline();
      pipeline->send( id, params );
      pipeline->send( id, raw );
      pipeline->send( text, digits );
      {
         auto source = bytes;
         pipeline->send( id, binary_parameter( source ) );
         source.front() = std::byte{ 42 };
      }
      pipeline->sync();
      TEST_ASSERT( pipeline->get_result().as< tao::pq::binary >() == bytes );
      TEST_ASSERT( pipeline->get_result().as< tao::pq::binary >() == bytes );
      TEST_ASSERT( pipeline->get_result().as< std::string >() == "\\x31323334" );
      TEST_ASSERT( pipeline->get_result().as< tao::pq::binary >() == bytes );
      pipeline->consume_sync();
      pipeline->finish();

      conn.execute( "CREATE TEMP TABLE binary_copy (value bytea, items bytea[])" );
      const std::vector< tao::pq::binary > items{ bytes, {} };
      tao::pq::table_writer writer( conn.direct(), "COPY binary_copy FROM STDIN" );
      writer.insert( view, items );
      TEST_ASSERT( writer.commit() == 1 );
      const auto row = conn.execute( "SELECT value, items FROM binary_copy" ).as< std::tuple< tao::pq::binary, std::vector< tao::pq::binary > > >();
      TEST_ASSERT( std::get< 0 >( row ) == bytes );
      TEST_ASSERT( std::get< 1 >( row ) == items );
   }

   void run()
   {
      const auto info = tao::pq::internal::test_database();
      const auto conn = tao::pq::connection::create( info );
      check_name_ownership( *conn );
      check_description( *conn );
      check_description_lifetime( info );
      check_description_timeout( info );
      check_deallocate( *conn );
      check_text_parameters( *conn );
      check_binary_parameters( *conn );
      const auto begin = conn->prepare( "BEGIN", "SELECT 42" );
      TEST_ASSERT( begin.name() == "BEGIN" );

      std::vector< std::string > events;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         TEST_ASSERT( sql == "BEGIN" );
         events.emplace_back( "sql" );
      };
      logger->connection.send_query_prepared.before = [ & ]( const auto&, std::string_view name, const auto&... ) {
         TEST_ASSERT( name == "BEGIN" );
         events.emplace_back( "prepared" );
      };
      conn->set_log_handler( logger );
      // The same name selects ordinary SQL as a view and prepared execution as an identifier.
      conn->execute( std::string_view( begin.name() ) );
      TEST_ASSERT( conn->transaction_status() == tao::pq::transaction_status::in_transaction );
      TEST_ASSERT( conn->execute( begin ).as< int >() == 42 );
      conn->reset_log_handler();
      TEST_ASSERT( events == std::vector< std::string >{ "sql", "prepared" } );
      conn->execute( "ROLLBACK" );

      conn->execute( "DEALLOCATE ALL" );
      check_missing( [ & ] { conn->execute( begin ); } );
      TEST_ASSERT( conn->is_idle() );
      conn->deallocate( begin );

      {
         const auto tr = conn->transaction();
         const auto id = conn->prepare( "lookup", "SELECT 42" );
         conn->deallocate( std::string_view( "lookup_suffix", 6 ) );
         conn->prepare( "lookup", "SELECT 17" );
         TEST_ASSERT( tr->execute( id ).as< int >() == 17 );
         conn->deallocate( id );
         conn->deallocate( "lookup"_prepared );
         TEST_ASSERT( tr->execute( "SELECT 1" ).as< int >() == 1 );
         tr->commit();
      }
      check_missing( [ & ] { conn->execute( "lookup"_prepared ); } );

      conn->execute( "PREPARE \"answer-v2\"(int) AS SELECT $1 + 1" );
      TEST_ASSERT( conn->execute( "answer-v2"_prepared, 41 ).as< int >() == 42 );
      conn->deallocate( "answer-v2" );
      check_missing( [ & ] { conn->execute( "answer-v2"_prepared, 41 ); } );
      conn->prepare( "answer-v2", "SELECT 17" );
      const auto other_name = [ & ] {
         const auto other = tao::pq::connection::create( info );
         const auto id = other->prepare( "answer-v2", "SELECT 23" );
         TEST_ASSERT( other->execute( id ).as< int >() == 23 );
         return id;
      }();
      TEST_ASSERT( conn->execute( other_name ).as< int >() == 17 );

      conn->execute( "CREATE TEMP TABLE prepared_copy ( n INTEGER )" );
      const auto write = conn->prepare( "write_rows", "COPY prepared_copy FROM STDIN" );
      const auto read = conn->prepare( "read_rows", "COPY prepared_copy TO STDOUT" );
      tao::pq::table_writer writer( conn->direct(), write );
      writer.insert( 42 );
      TEST_ASSERT( writer.commit() == 1 );
      tao::pq::table_reader reader( conn->direct(), read );
      TEST_ASSERT( reader.get_row() );
      TEST_ASSERT( reader.row().as< int >() == 42 );
      TEST_ASSERT( !reader.get_row() );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
