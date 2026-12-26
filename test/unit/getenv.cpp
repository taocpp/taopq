// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "../../example/connection_info.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cstdlib>
#include <stdexcept>
#include <string_view>

namespace
{
   void set_variable( const char* name, const char* value )
   {
#ifdef _WIN32
      TEST_ASSERT( _putenv_s( name, value ) == 0 );
#else
      TEST_ASSERT( setenv( name, value, 1 ) == 0 );
#endif
   }

   void check_missing_database()
   {
      try {
         (void)tao::pq::internal::test_database();
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ).contains( "TAOPQ_TEST_DATABASE" ) );
      }
   }

   void run()
   {
      TEST_ASSERT( !tao::pq::internal::getenv( "PATH" ).empty() );
      TEST_THROWS( tao::pq::internal::getenv( "TAOPQ_DOESNOTEXIST" ) );

      TEST_ASSERT( !tao::pq::internal::getenv( "PATH", "" ).empty() );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_DOESNOTEXIST", "" ).empty() );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_DOESNOTEXIST", "DEFAULT VALUE" ) == "DEFAULT VALUE" );

      // These changes are local to the unit test process.
#ifndef _WIN32
      TEST_ASSERT( unsetenv( "TAOPQ_TEST_DATABASE" ) == 0 );
      check_missing_database();
#endif
      set_variable( "TAOPQ_TEST_DATABASE", "" );  // The Microsoft CRT removes the variable for an empty value.
      check_missing_database();
      // Leave PGDATABASE to libpq, even when it contains a bare database name.
      set_variable( "PGDATABASE", "taopq_test" );
      set_variable( "TAOPQ_REQUIRE_TEST_DATABASE", "0" );
      TEST_ASSERT( connection_info().empty() );
      set_variable( "TAOPQ_REQUIRE_TEST_DATABASE", "1" );
      TEST_THROWS( connection_info() );
      set_variable( "TAOPQ_TEST_DATABASE", " \t" );
      check_missing_database();
      const auto* expected = "dbname=taopq_test application_name=getenv";
      set_variable( "TAOPQ_TEST_DATABASE", expected );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE" ) == expected );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "fallback" ) == expected );
      TEST_ASSERT( tao::pq::internal::test_database() == expected );
      TEST_ASSERT( connection_info() == expected );
      set_variable( "TAOPQ_REQUIRE_TEST_DATABASE", "0" );
      TEST_ASSERT( connection_info() == expected );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
