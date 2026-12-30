// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>

#include <tao/pq.hpp>

namespace
{
   template< typename Exception = tao::pq::error >
   void check_error( const std::string_view message, const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
         TEST_ASSERT( !std::string_view( e.what() ).empty() );
         if( !message.empty() ) {
            TEST_ASSERT( e.what() == message );
         }
      }
   }

   void check_pipeline_errors( tao::pq::connection& connection )
   {
      const auto pl = connection.pipeline();
      pl->sync();
      pl->send( "" );
      pl->send( "SELECT 42" );
      pl->sync();

      constexpr std::string_view message = "consume the pending synchronization marker before selecting a streaming mode";
      check_error< std::logic_error >( message, [ & ] { pl->set_single_row_mode(); } );
      check_error< std::logic_error >( message, [ & ] { pl->set_chunk_mode( { .rows_per_chunk = 2 } ); } );
      pl->consume_sync();

      // The empty query consumes one response without aborting the group.
      check_error( "unexpected empty query", [ & ] { std::ignore = pl->get_result(); } );
      TEST_ASSERT( pl->get_result().as< int >() == 42 );
      pl->consume_sync();
      pl->finish();
   }

   void check_diagnostics( tao::pq::connection& connection )
   {
      // Supply known fields independently of server language and catalog contents.
      try {
         connection.execute( "DO $$ BEGIN RAISE SQLSTATE 'ZZ999' USING MESSAGE = 'test message', "
                             "DETAIL = 'test detail', HINT = 'test hint', SCHEMA = 'test_schema', "
                             "TABLE = 'test_table', COLUMN = 'test_column', DATATYPE = 'test_type', "
                             "CONSTRAINT = 'test_constraint'; END $$" );
         TEST_FAILED;
      }
      catch( const tao::pq::sql_error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( tao::pq::sql_error ) );
         TEST_ASSERT( e.sqlstate == "ZZ999" );
         TEST_ASSERT( std::string_view( e.location().file_name() ).ends_with( "result.cpp" ) );
         TEST_ASSERT( e.location().line() != 0 );
         TEST_ASSERT( std::string_view( e.what() ).contains( "test message" ) );
         const auto& d = e.diagnostics;
         TEST_ASSERT( d.severity == "ERROR" );
         TEST_ASSERT( d.severity_localized );
         TEST_ASSERT( d.message_primary == "test message" );
         TEST_ASSERT( d.detail == "test detail" );
         TEST_ASSERT( d.hint == "test hint" );
         TEST_ASSERT( d.schema_name == "test_schema" );
         TEST_ASSERT( d.table_name == "test_table" );
         TEST_ASSERT( d.column_name == "test_column" );
         TEST_ASSERT( d.datatype_name == "test_type" );
         TEST_ASSERT( d.constraint_name == "test_constraint" );
         TEST_ASSERT( d.context );
         TEST_ASSERT( !d.statement_position );
         TEST_ASSERT( !d.internal_position );
         TEST_ASSERT( !d.internal_query );
         TEST_ASSERT( d.source_file );
         TEST_ASSERT( d.source_line );
         TEST_ASSERT( d.source_function );
      }

      // The two-byte UTF-8 character counts as one character.
      try {
         connection.execute( "SELECT '\xc3\xa9', )" );
         TEST_FAILED;
      }
      catch( const tao::pq::syntax_error& e ) {
         TEST_ASSERT( e.diagnostics.statement_position == 13 );
         TEST_ASSERT( !e.diagnostics.constraint_name );
      }

      try {
         connection.execute( "DO $$ BEGIN EXECUTE 'SELECT )'; END $$" );
         TEST_FAILED;
      }
      catch( const tao::pq::syntax_error& e ) {
         TEST_ASSERT( e.diagnostics.internal_query == "SELECT )" );
         TEST_ASSERT( e.diagnostics.internal_position == 8 );
         TEST_ASSERT( !e.diagnostics.statement_position );
      }
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();
      const auto connection = tao::pq::connection::create( connection_string );

      // Compare with libpq's localized message, including any trailing newline.
      const auto check_native = [ & ]( const std::string& operation, const auto& call ) {
         try {
            call();
            TEST_FAILED;
         }
         catch( const tao::pq::error& e ) {
            TEST_ASSERT( typeid( e ) == typeid( tao::pq::error ) );
            const auto native = connection->error_message();
            TEST_ASSERT( !native.empty() && ( e.what() == ( operation + " failed: " + native ) ) );
         }
      };
      check_native( "PQencryptPasswordConn()", [ & ] { std::ignore = connection->password( "test", "user", "unsupported" ); } );
      check_native( "PQescapeIdentifier()", [ & ] { connection->listen( "\xc3" ); } );  // Incomplete UTF-8 identifier.

      // Both notify overloads send the channel as a text parameter.
      const auto check_encoding_error = []( const auto& operation ) {
         try {
            operation();
            TEST_FAILED;
         }
         catch( const tao::pq::character_not_in_repertoire& e ) {
            TEST_ASSERT( e.sqlstate == "22021" );
         }
      };
      check_encoding_error( [ & ] { connection->notify( "\xc3" ); } );
      check_encoding_error( [ & ] { connection->notify( "\xc3", "payload" ); } );
      check_encoding_error( [ & ] { connection->notify( "events", "\xc3" ); } );

      check_diagnostics( *connection );
      check_pipeline_errors( *connection );

      check_error( "unexpected empty query", [ & ] { connection->execute( "" ); } );
      check_error( "unexpected empty query", [ & ] { connection->execute( std::string_view{} ); } );
      // An empty prefix must not execute the query at data().
      const auto prefix = std::string_view( "SELECT 1" ).substr( 0, 0 );
      check_error( "unexpected empty query", [ & ] { connection->execute( prefix ); } );
      check_error< std::logic_error >( "no pending result", [ & ] { std::ignore = connection->direct()->get_result(); } );
      check_error< std::logic_error >( "no pending query", [ & ] { connection->direct()->set_single_row_mode(); } );
      check_error< std::logic_error >( "no pending query", [ & ] { connection->direct()->set_chunk_mode( { .rows_per_chunk = 2 } ); } );
      check_error( "COPY reader requires COPY TO STDOUT", [ & ] { tao::pq::table_reader reader( connection->direct(), "SELECT 1" ); } );
      check_error( "COPY writer requires COPY FROM STDIN", [ & ] { tao::pq::table_writer writer( connection->direct(), "SELECT 1" ); } );
      check_error( "unexpected empty query", [ & ] { tao::pq::table_writer writer( connection->direct(), "" ); } );
      check_error( "COPY writer requires COPY FROM STDIN, got COPY TO STDOUT", [ & ] { tao::pq::table_writer writer( connection->direct(), "COPY (SELECT 1) TO STDOUT" ); } );
      connection->execute( "CREATE TEMP TABLE copy_direction (n integer)" );
      check_error< tao::pq::query_canceled >( {}, [ & ] { tao::pq::table_reader reader( connection->direct(), "COPY copy_direction FROM STDIN" ); } );
      check_error( "unexpected COPY TO STDOUT, use table_reader", [ & ] { connection->execute( "COPY (SELECT 1) TO STDOUT" ); } );
      TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );

      // A server-reported 08000 must remain distinguishable from a local connection failure.
      try {
         connection->execute( "DO $$ BEGIN RAISE EXCEPTION 'test' USING ERRCODE = '08000'; END $$" );
         TEST_FAILED;
      }
      catch( const tao::pq::connection_exception& e ) {
         TEST_ASSERT( e.sqlstate == "08000" );
      }

      // RAISE lets older servers exercise newer SQLSTATE mappings too.
      try {
         connection->execute( "DO $$ BEGIN RAISE EXCEPTION 'test' USING ERRCODE = '10608'; END $$" );
         TEST_FAILED;
      }
      catch( const tao::pq::invalid_argument_for_xquery& e ) {
         TEST_ASSERT( e.sqlstate == "10608" );
      }

      connection->execute( "DROP TABLE IF EXISTS tao_exception_test" );

      TEST_THROWS( connection->execute( "SELECT a FROM tao_exception_test" ) );

      connection->execute( "CREATE TABLE tao_exception_test ( a TEXT PRIMARY KEY, b TEXT NOT NULL )" );

      TEST_THROWS( connection->execute( "SELECT c FROM tao_exception_test" ) );

      TEST_THROWS( connection->execute( "FOO BAR BAZ" ) );
      try {
         connection->execute( "SELECT 1/0" );
         TEST_FAILED;
      }
      catch( const tao::pq::division_by_zero& e ) {
         TEST_ASSERT( e.sqlstate == "22012" );
      }
      TEST_THROWS( connection->execute( "SELECT * FROM tao_exception_test WHERE a = 42" ) );
      TEST_THROWS( connection->execute( "SELECT * FROM tao_exception_test WHERE a[0] = 'FOO'" ) );

      const auto id = connection->prepare( "send_test", "SELECT 42" );
      const auto tr = connection->direct();
      connection->close();
      check_error< tao::pq::connection_error >( "PQsendQueryParams() failed: no diagnostic available", [ & ] { tr->send( "SELECT 42" ); } );
      check_error< tao::pq::connection_error >( "PQsendQueryPrepared() failed: no diagnostic available", [ & ] { tr->send( id ); } );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
