// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <clocale>
#include <initializer_list>
#include <iostream>
#include <string_view>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   void check_parameters( tao::pq::connection& c )
   {
      // Check the values on the server independently of floating-point result parsing.
      const std::vector< double > values{ 1.5, 2.5 };
      TEST_ASSERT( c.execute( "SELECT cardinality($1::float8[])", values ).as< int >() == 2 );
      TEST_ASSERT( c.execute( "SELECT $1::float8[] = ARRAY[1.5,2.5]::float8[]", values ).as< bool >() );

      const tao::pq::parameter< 2 > params( 1.5F, -2.5L );
      TEST_ASSERT( c.execute( "SELECT $1::real = 1.5 AND $2::numeric = -2.5", params ).as< bool >() );

      const auto tr = c.transaction();
      tr->execute( "CREATE TEMP TABLE floating_params (x numeric, a float8[])" );
      tao::pq::table_writer writer( tr, "COPY floating_params FROM STDIN" );
      writer.insert( -2.5L, values );
      TEST_ASSERT( writer.commit() == 1 );
      TEST_ASSERT( tr->execute( "SELECT x = -2.5 AND a = ARRAY[1.5,2.5]::float8[] FROM floating_params" ).as< bool >() );
      tr->rollback();
   }

   void run()
   {
      const auto c = tao::pq::connection::create( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" ) );
      check_parameters( *c );

      // This executable runs in its own process. Only the test changes LC_NUMERIC.
      for( const auto* name : { "de_DE.UTF-8", "fr_FR.UTF-8", "German_Germany.1252" } ) {
         if( std::setlocale( LC_NUMERIC, name ) && std::string_view( std::localeconv()->decimal_point ) == "," ) {
            std::cout << "Testing LC_NUMERIC=" << name << '\n';
            check_parameters( *c );
            TEST_ASSERT( std::string_view( std::localeconv()->decimal_point ) == "," );
            return;
         }
      }
      std::cout << "No decimal-comma locale available. Tested the C locale only.\n";
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
