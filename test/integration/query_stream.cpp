// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;
   using internal::expect;

   template< typename T >
   concept pollable = requires( T& t ) { t.poll(); };

   static_assert( !std::is_convertible_v< int, stream_options > );
   static_assert( internal::valid_attempt< query_stream > );
   static_assert( !pollable< query_stream > );

   constexpr stream_options two_rows{ .rows_per_chunk = 2 };

   auto next( query_stream& stream ) -> result
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         if( auto r = stream.poll_next() ) {
            return std::move( *r );
         }
         internal::wait_for_interest( stream.interest(), deadline );
      }
   }

   auto next_chunk( query_stream& stream, const std::size_t rows ) -> result
   {
      auto chunk = next( stream );
      TEST_ASSERT( chunk.status() == result_status::tuples_chunk );
      TEST_ASSERT( chunk.size() == rows );
      return chunk;
   }

   void expect_inactive( query_stream& stream )
   {
      expect( [ & ] { return stream.poll_next(); } );
      expect( [ & ] { return stream.interest(); } );
      expect( [ & ] { return stream.make_cancel_handle(); } );
   }

   void expect_end( query_stream& stream )
   {
      const auto r = next( stream );
      TEST_ASSERT( ( r.status() == result_status::tuples_ok ) && r.empty() );
      expect_inactive( stream );
   }

   void check_submission( connection& c )
   {
      c.execute( "CREATE TEMP TABLE items (id integer)" );
      for( const int rows : { -1, 0 } ) {
         expect< std::invalid_argument >( [ & ] { return c.stream_start( { .rows_per_chunk = rows }, "INSERT INTO items VALUES (1)" ); } );
      }
      expect< std::invalid_argument >( [ & ] { return c.stream_start( two_rows, "SELECT $1", std::string( "a\0b", 3 ) ); } );
      auto empty = c.stream_start( two_rows, "SELECT * FROM items" );
      expect_end( empty );
      auto command = c.stream_start( two_rows, "INSERT INTO items VALUES (42)" );
      TEST_ASSERT( next( command ).status() == result_status::command_ok );
      expect_inactive( command );

      const auto tr = c.direct();
      expect( [ & ] { return tr->pipeline(); } );

      tr->send( "SELECT id FROM items" );
      expect( [ & ] { return tr->stream_start( two_rows, "SELECT 1" ); } );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );

      const auto pl = tr->pipeline();
      expect( [ & ] { return tr->stream_start( two_rows, "SELECT 1" ); } );
      pl->finish();
   }

   void check_chunks( connection& c )
   {
      const auto id = c.prepare( "series", "SELECT generate_series(1, $1::integer)" );
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      auto stream = c.stream_start( two_rows, id, parameter( 3 ) );
      const auto first = next_chunk( stream, 2 );
      auto moved = std::move( stream );
      expect_inactive( stream );
      TEST_ASSERT( next_chunk( moved, 1 ).as< int >() == 3 );
      expect_end( moved );
      TEST_ASSERT( ( first[ 0 ].as< int >() == 1 ) && ( first[ 1 ].as< int >() == 2 ) );

      auto single = c.stream_start( { .rows_per_chunk = 1 }, "SELECT generate_series(1, 2)" );
      for( int i = 1; i <= 2; ++i ) {
         TEST_ASSERT( next_chunk( single, 1 ).as< int >() == i );
      }
      expect_end( single );
      TEST_ASSERT( complete_attempt( c.execute_start( "SELECT 42" ) ).as< int >() == 42 );
   }

   void check_conversion_failure( connection& c )
   {
      auto stream = c.stream_start( two_rows, "SELECT unnest(ARRAY['bad', '2', '3', '4', '5'])" );
      const auto first = next_chunk( stream, 2 );
      expect< conversion_error >( [ & ] { return first[ 0 ].as< int >(); } );
      TEST_ASSERT( first[ 1 ].as< int >() == 2 );
      const auto second = next_chunk( stream, 2 );
      TEST_ASSERT( ( second[ 0 ].as< int >() == 3 ) && ( second[ 1 ].as< int >() == 4 ) );
      TEST_ASSERT( next_chunk( stream, 1 ).as< int >() == 5 );
      expect_end( stream );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_recovery( connection& c )
   {
      constexpr auto sql = "SELECT 12 / i FROM generate_series(3, 0, -1) i";
      const auto expect_late_error = []( query_stream stream ) {
         next_chunk( stream, 2 );
         expect< division_by_zero >( [ & ] { return next( stream ); } );
         expect_inactive( stream );
      };
      expect_late_error( c.stream_start( two_rows, sql ) );
      TEST_ASSERT( c.is_idle() );

      // The short chunk arrives before PostgreSQL checks the deferred constraint.
      c.execute( "CREATE TEMP TABLE deferred_stream (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      auto stream = c.stream_start( { .rows_per_chunk = 3 }, "INSERT INTO deferred_stream VALUES (1), (1) RETURNING id" );
      next_chunk( stream, 2 );
      expect< unique_violation >( [ & ] { return next( stream ); } );
      expect_inactive( stream );
      TEST_ASSERT( c.is_idle() );
      TEST_ASSERT( c.execute( "SELECT * FROM deferred_stream" ).empty() );

      const auto parent = complete_attempt( c.transaction_start() );
      const auto child = complete_attempt( parent->subtransaction_start() );
      expect_late_error( child->stream_start( two_rows, sql ) );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      TEST_ASSERT( complete_attempt( child->rollback_start() ) );
      TEST_ASSERT( complete_attempt( parent->execute_start( "SELECT 42" ) ).as< int >() == 42 );
      TEST_ASSERT( complete_attempt( parent->commit_start() ) );
   }

   void check_cancel( connection& c, connection& other )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17424, $1::integer)", c.backend_pid() );
      const auto tr = c.transaction();

      // Three large rows force the server to flush the first two-row chunk.
      // The third row cannot complete another chunk while the fourth waits
      // for the advisory lock.
      auto stream = tr->stream_start( two_rows, "SELECT repeat('x', 65536) FROM generate_series(1, 3) "
                                                "UNION ALL SELECT 'last' FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      next_chunk( stream, 2 );
      TEST_ASSERT( !stream.poll_next() );
      TEST_ASSERT( stream.interest().read && !stream.interest().write );
      expect( [ & ] { return tr->rollback_start(); } );
      TEST_ASSERT( !tr->has_pending_result() );
      expect( [ & ] { return tr->try_get_result(); } );
      expect( [ & ] { return tr->execute_start( "SELECT 1" ); } );
      expect( [ & ] { return c.make_cancel_handle(); } );
      expect( [ & ] { c.consume_input(); } );
      TEST_ASSERT( complete_attempt( stream.make_cancel_handle().cancel_start() ) );
      expect< query_canceled >( [ & ] { return next( stream ); } );
      expect_inactive( stream );
      TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_pool( const std::string& info, const session_reset reset )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1, .reset = reset } );
      auto stream = pool->connection()->stream_start( two_rows, "SELECT pg_backend_pid()" );
      const auto chunk = next_chunk( stream, 1 );
      const auto stats = pool->statistics();
      TEST_ASSERT( ( stats.borrowed == 1 ) && ( stats.idle == 0 ) );
      expect_end( stream );
      TEST_ASSERT( pool->statistics().borrowed == 0 );
      if( reset == session_reset::preserve ) {
         TEST_ASSERT( pool->statistics().idle == 0 );
      }
      else {
         TEST_ASSERT( complete_attempt( pool->connection_start() )->backend_pid() == chunk.as< int >() );
      }
   }

   void check_abandonment( connection& c, connection& other )
   {
      {
         auto stream = c.stream_start( two_rows, "SELECT 42" );
         TEST_ASSERT( next_chunk( stream, 1 ).as< int >() == 42 );
         stream = other.stream_start( two_rows, "SELECT 1" );
         TEST_ASSERT( !c.is_open() );
      }
      TEST_ASSERT( !other.is_open() );
   }

   void check_copy( connection& c )
   {
      auto copy = c.stream_start( two_rows, "COPY (SELECT 1) TO STDOUT" );
      expect< error >( [ & ] { return next( copy ); } );
      TEST_ASSERT( !c.is_open() );
      expect_inactive( copy );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_submission( *connection::create( info ) );
      check_chunks( *connection::create( info ) );
      check_conversion_failure( *connection::create( info ) );
      check_recovery( *connection::create( info ) );
      check_cancel( *connection::create( info ), *connection::create( info ) );
      check_pool( info, session_reset::preserve );
      check_pool( info, session_reset::discard_all );
      check_abandonment( *connection::create( info ), *connection::create( info ) );
      check_copy( *connection::create( info ) );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
