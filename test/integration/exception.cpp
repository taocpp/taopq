// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <string_view>
#include <tuple>
#include <typeinfo>

#include <tao/pq.hpp>

namespace
{
   void check_error( const std::string_view message, const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const tao::pq::error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( tao::pq::error ) );
         TEST_ASSERT( !std::string_view( e.what() ).empty() );
         if( !message.empty() ) {
            TEST_ASSERT( e.what() == message );
         }
      }
   }

   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      const auto connection = tao::pq::connection::create( connection_string );

      // libpq supplies localized messages for these failures.
      check_error( {}, [ & ] { std::ignore = connection->password( "test", "user", "unsupported" ); } );
      connection->execute( "SET client_encoding TO 'UTF8'" );
      check_error( {}, [ & ] { connection->notify( "\xc3" ); } );  // Incomplete UTF-8 identifier.

      check_error( "unexpected empty query", [ & ] { connection->execute( "" ); } );
      check_error( "unable to obtain result", [ & ] { std::ignore = connection->direct()->get_result(); } );
      check_error( "unable to switch to single row mode", [ & ] { connection->direct()->set_single_row_mode(); } );
      check_error( "unable to switch to chunk mode", [ & ] { connection->direct()->set_chunk_mode( 2 ); } );
      check_error( "expected COPY TO statement", [ & ] { tao::pq::table_reader reader( connection->direct(), "SELECT 1" ); } );
      check_error( "expected COPY FROM statement", [ & ] { tao::pq::table_writer writer( connection->direct(), "SELECT 1" ); } );
      check_error( "unexpected empty query", [ & ] { tao::pq::table_writer writer( connection->direct(), "" ); } );
      check_error( "unexpected COPY TO statement", [ & ] { connection->execute( "COPY (SELECT 1) TO STDOUT" ); } );
      TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );

      {
         const auto pipeline = connection->pipeline();
         check_error( "unable to obtain result", [ & ] { pipeline->consume_sync(); } );
         pipeline->sync();
         pipeline->consume_sync();
         pipeline->finish();
      }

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
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
