// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <cstddef>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <string_view>

#include <tao/pq.hpp>

namespace
{
   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );

      // open a connection to the database
      const auto conn = tao::pq::connection::create( connection_string );

      conn->execute( "DROP TABLE IF EXISTS tao_chunk_mode" );
      conn->execute( "CREATE TABLE tao_chunk_mode ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

      conn->prepare( "insert_user", "INSERT INTO tao_chunk_mode ( name, age ) VALUES ( $1, $2 )" );
      conn->execute( "insert_user", "Daniel", 42 );
      conn->execute( "insert_user", "Tom", 41 );
      conn->execute( "insert_user", "Jerry", 29 );
      conn->execute( "insert_user", "Alice", 32 );
      conn->execute( "insert_user", "Bob", 19 );
      conn->execute( "insert_user", "Charlie", 45 );

      const auto tr = conn->transaction();
      const auto check_chunks = [ & ]( const int rows, const std::initializer_list< std::size_t > sizes ) {
         tr->send( "SELECT name, age FROM tao_chunk_mode ORDER BY age" );
         int previous_age = 0;
         tr->set_chunk_mode( rows );
         for( const auto size : sizes ) {
            const auto result = tr->get_result();
            TEST_ASSERT( result.status() == tao::pq::result_status::tuples_chunk );
            TEST_ASSERT( result.size() == size );
            for( const auto& row : result ) {
               TEST_ASSERT( !row[ "name" ].as< std::string_view >().empty() );
               const auto age = row[ "age" ].as< int >();
               TEST_ASSERT( age > previous_age );
               previous_age = age;
            }
         }
         const auto end = tr->get_result();
         TEST_ASSERT( end.status() == tao::pq::result_status::tuples_ok );
         TEST_ASSERT( end.empty() );
      };
      check_chunks( 2, { 2, 2, 2 } );
      check_chunks( 4, { 4, 2 } );

      TEST_THROWS( tr->set_single_row_mode() );
      TEST_THROWS( tr->set_chunk_mode( 2 ) );

      tr->send( "SELECT name, age FROM tao_chunk_mode" );
      TEST_THROWS( tr->set_chunk_mode( 0 ) );
      TEST_THROWS( tr->set_chunk_mode( -1 ) );
      tr->set_chunk_mode( 2 );
      tr->set_chunk_mode( 4 );
      tr->set_single_row_mode();
      tr->set_chunk_mode( 2 );
      TEST_THROWS( tr->set_chunk_mode( -1 ) );
   }

}  // namespace

auto main() -> int  // NOLINT(bugprone-exception-escape)
{
   try {
      run();
   }
   // LCOV_EXCL_START
   catch( const std::exception& e ) {
      std::cerr << "exception: " << e.what() << '\n';
      throw;
   }
   catch( ... ) {
      std::cerr << "unknown exception\n";
      throw;
   }
   // LCOV_EXCL_STOP
}
