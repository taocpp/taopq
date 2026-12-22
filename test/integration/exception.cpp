// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>

namespace
{
   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      const auto connection = tao::pq::connection::create( connection_string );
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
      TEST_THROWS( connection->execute( "SELECT 1/0" ) );
      TEST_THROWS( connection->execute( "SELECT * FROM tao_exception_test WHERE a = 42" ) );
      TEST_THROWS( connection->execute( "SELECT * FROM tao_exception_test WHERE a[0] = 'FOO'" ) );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
