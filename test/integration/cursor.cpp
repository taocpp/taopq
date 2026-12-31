// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <string>
#include <tuple>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   void check_batches( connection& c )
   {
      const auto tr = c.transaction();
      tr->execute( "CREATE TEMP TABLE users (id integer, name text, active boolean) ON COMMIT DROP" );
      tr->execute( "INSERT INTO users (id, name, active) SELECT i, 'user' || i, i <> 102 FROM generate_series(0, 102) AS i" );
      const int last_id = 0;
      tr->execute( "DECLARE active_users NO SCROLL CURSOR FOR "
                   "SELECT id, name FROM users WHERE active AND id > $1 ORDER BY id",
                   last_id );

      int expected = 1;
      while( true ) {
         const auto batch = tr->execute( "FETCH FORWARD 100 FROM active_users" );
         TEST_ASSERT( batch.columns() == 2 );
         if( batch.empty() ) {
            break;
         }
         TEST_ASSERT( batch.size() == ( ( expected == 1 ) ? 100U : 1U ) );
         for( const auto [ id, name ] : batch.iter< std::tuple< int, std::string > >() ) {
            TEST_ASSERT( id == expected );
            TEST_ASSERT( name == ( "user" + std::to_string( id ) ) );
            ++expected;
         }
         TEST_ASSERT( tr->execute( "SELECT count(*) FROM users" ).as< int >() == 103 );
      }
      TEST_ASSERT( expected == 102 );
      tr->execute( "CLOSE active_users" );
      tr->commit();
   }

   void check_cleanup( connection& c )
   {
      const std::string name = "early \"exit\"";
      const auto quoted = c.quote_identifier( name );
      const auto exists = "SELECT EXISTS (SELECT FROM pg_cursors WHERE name = $1)";
      for( const bool commit : { true, false } ) {
         const auto tr = c.transaction();
         tr->execute( "DECLARE " + quoted + " NO SCROLL CURSOR FOR SELECT generate_series(1, 10)" );
         TEST_ASSERT( tr->execute( "FETCH NEXT FROM " + quoted ).as< int >() == 1 );
         tr->execute( "CLOSE " + quoted );
         TEST_ASSERT( !tr->execute( exists, name ).as< bool >() );

         tr->execute( "DECLARE " + quoted + " NO SCROLL CURSOR FOR SELECT 42" );
         TEST_ASSERT( tr->execute( exists, name ).as< bool >() );
         if( commit ) {
            tr->commit();
         }
         else {
            tr->rollback();
         }
         TEST_ASSERT( !c.execute( exists, name ).as< bool >() );
      }
   }

   void check_savepoint( connection& c )
   {
      const auto tr = c.transaction();
      tr->execute( "DECLARE numbers SCROLL CURSOR FOR SELECT generate_series(1, 5)" );
      const auto child = tr->subtransaction();
      child->execute( "DECLARE nested_cursor CURSOR FOR SELECT 42" );
      child->execute( "MOVE FORWARD 2 FROM numbers" );
      child->rollback();
      TEST_ASSERT( tr->execute( "FETCH NEXT FROM numbers" ).as< int >() == 3 );
      TEST_ASSERT( tr->execute( "FETCH PRIOR FROM numbers" ).as< int >() == 2 );
      TEST_ASSERT( tr->execute( "SELECT count(*) FROM pg_cursors WHERE name = 'nested_cursor'" ).as< int >() == 0 );
      tr->commit();
   }

   void check_hold( connection& c )
   {
      const auto tr = c.transaction();
      tr->execute( "DECLARE held NO SCROLL CURSOR WITH HOLD FOR SELECT 42" );
      tr->commit();
      TEST_ASSERT( c.execute( "FETCH NEXT FROM held" ).as< int >() == 42 );
      c.execute( "CLOSE held" );
   }

   void run()
   {
      const auto c = connection::create( internal::test_database() );
      check_batches( *c );
      check_cleanup( *c );
      check_savepoint( *c );
      check_hold( *c );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
