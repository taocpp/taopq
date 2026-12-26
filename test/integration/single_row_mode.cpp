// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <iostream>
#include <string>

#include <tao/pq.hpp>

namespace
{
   void check_conversion_failure( const std::string& info )
   {
      for( const bool drain : { true, false } ) {
         const auto connection = tao::pq::connection::create( info );
         {
            const auto tr = connection->direct();
            tr->send( "SELECT $1 AS name", tao::pq::null );
            tr->set_single_row_mode();
            const auto row = tr->get_result();
            try {
               (void)row.as< std::string >();
               TEST_FAILED;
            }
            catch( const tao::pq::conversion_error& ) {
               // Only the final empty result is outstanding.
               if( drain ) {
                  TEST_ASSERT( tr->get_result().empty() );
               }
            }
         }
         if( drain ) {
            TEST_ASSERT( connection->execute( "SELECT 1" ).as< int >() == 1 );
         }
         else {
            TEST_ASSERT( !connection->is_open() );
         }
      }
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();
      check_conversion_failure( connection_string );

      // open a connection to the database
      const auto conn = tao::pq::connection::create( connection_string );

      conn->execute( "DROP TABLE IF EXISTS tao_single_row_mode" );
      conn->execute( "CREATE TABLE tao_single_row_mode ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

      const auto insert_user = conn->prepare( "insert_user", "INSERT INTO tao_single_row_mode ( name, age ) VALUES ( $1, $2 )" );
      const auto select_users = conn->prepare( "select_users", "SELECT name, age FROM tao_single_row_mode" );
      conn->execute( insert_user, "Morgan", 42 );
      conn->execute( insert_user, "Tom", 41 );
      conn->execute( insert_user, "Jerry", 29 );

      const auto tr = conn->transaction();
      tr->send( select_users );
      tr->set_single_row_mode();

      while( true ) {
         // in single row mode, each result contains either
         // a single row or no row when the end is reached.
         const auto result = tr->get_result();
         if( result.empty() ) {
            TEST_ASSERT( result.command_tag() == "SELECT 3" );
            break;
         }
         TEST_ASSERT( result.command_tag().empty() );

         // the loop is unnecessary for single row mode,
         // but in chunked mode multiple rows per result are possible.
         for( const auto& row : result ) {
            std::cout << row[ "name" ].as< std::string >() << " is "
                      << row[ "age" ].as< unsigned >() << " years old.\n";
         }
      }

      TEST_THROWS( tr->set_single_row_mode() );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
