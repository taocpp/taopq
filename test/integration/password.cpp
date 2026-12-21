// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <format>
#include <string>

#include <tao/pq.hpp>

namespace
{
   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );

      // open a connection to the database
      const auto conn = tao::pq::connection::create( connection_string );

      // prevent cleartext passwords from showing up in logs, traces, etc.
      const std::string cleartext_password = "secret123";
      const auto encrypted_password = conn->password( cleartext_password, "tao_test_role" );

      // execute commands
      conn->execute( "DROP ROLE IF EXISTS tao_test_role" );
      conn->execute( std::format( "CREATE ROLE tao_test_role PASSWORD '{}'", encrypted_password ) );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
