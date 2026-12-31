// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <tao/pq.hpp>

namespace
{
   template< typename Exception >
   void reject( const auto& operation )
   {
      try {
         operation();
      }
      catch( const Exception& ) {
         return;
      }
      TEST_FAILED;
   }

   void check_conversion_failure( const std::string& info )
   {
      for( const bool drain : { true, false } ) {
         const auto connection = tao::pq::connection::create( info );
         {
            const auto tr = connection->direct();
            tr->send( "SELECT $1 AS name", tao::pq::null );
            tr->set_chunk_mode( { .rows_per_chunk = 1 } );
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

      const auto conn = tao::pq::connection::create( connection_string );

      conn->execute( "DROP TABLE IF EXISTS tao_chunk_mode" );
      conn->execute( "CREATE TABLE tao_chunk_mode ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

      const auto insert_user = conn->prepare( "insert_user", "INSERT INTO tao_chunk_mode ( name, age ) VALUES ( $1, $2 )" );
      const auto select_users = conn->prepare( "select_users", "SELECT name, age FROM tao_chunk_mode ORDER BY age" );
      conn->execute( insert_user, "Morgan", 42 );
      conn->execute( insert_user, "Tom", 41 );
      conn->execute( insert_user, "Jerry", 29 );
      conn->execute( insert_user, "Alice", 32 );
      conn->execute( insert_user, "Bob", 19 );
      conn->execute( insert_user, "Charlie", 45 );

      const auto tr = conn->transaction();
      const auto check_chunks = [ & ]( const int rows, const std::initializer_list< std::size_t > sizes ) {
         tr->send( select_users );
         int previous_age = 0;
         tr->set_chunk_mode( { .rows_per_chunk = rows } );
         bool received_tag = false;
         for( const auto size : sizes ) {
            const auto result = tr->get_result();
            TEST_ASSERT( result.status() == tao::pq::result_status::tuples_chunk );
            // The tag can arrive on the final partial chunk or on the empty result.
            if( const auto tag = result.command_tag(); !tag.empty() ) {
               TEST_ASSERT( size < static_cast< std::size_t >( rows ) );
               TEST_ASSERT( tag == "SELECT 6" );
               received_tag = true;
            }
            TEST_ASSERT( result.type( 0 ) == tao::pq::oid::text );
            TEST_ASSERT( result.size() == size );
            for( const auto row : result ) {
               TEST_ASSERT( !row[ "name" ].as< std::string_view >().empty() );
               const auto age = row[ "age" ].as< int >();
               TEST_ASSERT( age > previous_age );
               previous_age = age;
            }
         }
         const auto end = tr->get_result();
         TEST_ASSERT( end.status() == tao::pq::result_status::tuples_ok );
         TEST_ASSERT( end.command_tag() == ( received_tag ? "" : "SELECT 6" ) );
         TEST_ASSERT( end.empty() );
      };
      check_chunks( 1, { 1, 1, 1, 1, 1, 1 } );
      check_chunks( 2, { 2, 2, 2 } );
      check_chunks( 4, { 4, 2 } );

      tr->send( "DELETE FROM tao_chunk_mode WHERE FALSE RETURNING name" );
      tr->set_chunk_mode( { .rows_per_chunk = 2 } );
      const auto empty = tr->get_result();
      TEST_ASSERT( empty.empty() && ( empty.status() == tao::pq::result_status::tuples_ok ) );

      tr->send( "DELETE FROM tao_chunk_mode WHERE FALSE" );
      tr->set_chunk_mode( { .rows_per_chunk = 2 } );
      TEST_ASSERT( tr->get_result().status() == tao::pq::result_status::command_ok );

      const auto log = std::make_shared< tao::pq::log >();
      log->connection.set_chunk_mode.before = []( const auto&... ) { TEST_FAILED; };
      conn->set_log_handler( log );
      reject< std::logic_error >( [ & ] { tr->set_chunk_mode( { .rows_per_chunk = 2 } ); } );

      tr->send( select_users );
      reject< std::invalid_argument >( [ & ] { tr->set_chunk_mode( {} ); } );
      reject< std::invalid_argument >( [ & ] { tr->set_chunk_mode( { .rows_per_chunk = 0 } ); } );
      reject< std::invalid_argument >( [ & ] { tr->set_chunk_mode( { .rows_per_chunk = -1 } ); } );
      conn->reset_log_handler();
      tr->set_chunk_mode( { .rows_per_chunk = 4 } );
      tr->set_chunk_mode( { .rows_per_chunk = 2 } );
      reject< std::invalid_argument >( [ & ] { tr->set_chunk_mode( { .rows_per_chunk = -1 } ); } );
      for( int i = 0; i < 3; ++i ) {
         TEST_ASSERT( tr->get_result().size() == 2 );
      }
      TEST_ASSERT( tr->get_result().empty() );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
