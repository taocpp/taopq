// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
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
         TEST_ASSERT( std::string_view( e.what() ).contains( "TAOPQ_TEST_CONNECTION_STRING" ) );
      }
   }

   void run()
   {
      TEST_ASSERT( !tao::pq::internal::getenv( "PATH" ).empty() );
      TEST_THROWS( tao::pq::internal::getenv( "TAOPQ_DOESNOTEXIST" ) );

      TEST_ASSERT( !tao::pq::internal::getenv( "PATH", "" ).empty() );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_DOESNOTEXIST", "" ).empty() );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_DOESNOTEXIST", "DEFAULT VALUE" ) == "DEFAULT VALUE" );

      // A standalone example setting must never select the test database.
      set_variable( "TAOPQ_CONNECTION_STRING", "dbname=application" );
#ifndef _WIN32
      TEST_ASSERT( unsetenv( "TAOPQ_TEST_CONNECTION_STRING" ) == 0 );
      check_missing_database();
#endif
      set_variable( "TAOPQ_TEST_CONNECTION_STRING", "" );  // The Microsoft CRT removes the variable for an empty value.
      check_missing_database();
      set_variable( "TAOPQ_TEST_CONNECTION_STRING", " \t" );
      check_missing_database();
      const auto* expected = "dbname=taopq_test application_name=getenv";
      set_variable( "TAOPQ_TEST_CONNECTION_STRING", expected );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_TEST_CONNECTION_STRING" ) == expected );
      TEST_ASSERT( tao::pq::internal::getenv( "TAOPQ_TEST_CONNECTION_STRING", "fallback" ) == expected );
      TEST_ASSERT( tao::pq::internal::test_database() == expected );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
