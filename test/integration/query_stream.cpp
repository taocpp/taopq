// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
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

   constexpr stream_options options{ .rows_per_chunk = 2 };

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

   void inactive( query_stream& stream )
   {
      expect( [ & ] { return stream.poll_next(); } );
      expect( [ & ] { return stream.interest(); } );
      expect( [ & ] { return stream.make_cancel_handle(); } );
   }

   void finish( query_stream& stream )
   {
      const auto r = next( stream );
      TEST_ASSERT( ( r.status() == result_status::tuples_ok ) && r.empty() );
      inactive( stream );
   }

   void check_submission( connection& c )
   {
      c.execute( "CREATE TEMP TABLE items (id integer)" );
      for( const int rows : { -1, 0 } ) {
         expect< std::invalid_argument >( [ & ] { return c.stream_start( { .rows_per_chunk = rows }, "INSERT INTO items VALUES (1)" ); } );
      }
      expect< std::invalid_argument >( [ & ] { return c.stream_start( options, "SELECT $1", std::string( "a\0b", 3 ) ); } );
      auto empty = c.stream_start( options, "SELECT * FROM items" );
      finish( empty );
      auto command = c.stream_start( options, "INSERT INTO items VALUES (42)" );
      TEST_ASSERT( next( command ).status() == result_status::command_ok );
      inactive( command );

      const auto tr = c.direct();
      expect( [ & ] { c.enter_pipeline_mode(); } );
      tr->execute( "SELECT 1" );
      c.enter_pipeline_mode();
      expect( [ & ] { return tr->stream_start( options, "SELECT 1" ); } );
      c.exit_pipeline_mode();
      tr->send( "SELECT 42" );
      expect( [ & ] { return tr->stream_start( options, "SELECT 1" ); } );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );
   }

   void check_chunks( connection& c )
   {
      const auto id = c.prepare( "series", "SELECT generate_series(1, $1::integer)" );
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( int, bool, int ) -> poll::status { TEST_FAILED; } );
      auto stream = c.stream_start( options, id, parameter( 3 ) );
      const auto first = next( stream );
      TEST_ASSERT( ( first.status() == result_status::tuples_chunk ) && ( first.size() == 2 ) );
      auto moved = std::move( stream );
      inactive( stream );
      const auto last = next( moved );
      TEST_ASSERT( ( last.status() == result_status::tuples_chunk ) && ( last.as< int >() == 3 ) );
      finish( moved );
      TEST_ASSERT( ( first[ 0 ].as< int >() == 1 ) && ( first[ 1 ].as< int >() == 2 ) );

      auto single = c.stream_start( { .rows_per_chunk = 1 }, "SELECT generate_series(1, 2)" );
      for( int i = 1; i <= 2; ++i ) {
         const auto r = next( single );
         TEST_ASSERT( ( r.status() == result_status::tuples_chunk ) && ( r.as< int >() == i ) );
      }
      finish( single );
      TEST_ASSERT( complete_attempt( c.execute_start( "SELECT 42" ) ).as< int >() == 42 );
   }

   void check_recovery( connection& c )
   {
      constexpr auto sql = "SELECT 12 / i FROM generate_series(3, 0, -1) i";
      const auto fail = []( query_stream stream ) {
         TEST_ASSERT( next( stream ).size() == 2 );
         expect< division_by_zero >( [ & ] { return next( stream ); } );
         inactive( stream );
      };
      fail( c.stream_start( options, sql ) );
      TEST_ASSERT( c.is_idle() );

      const auto parent = complete_attempt( c.transaction_start() );
      const auto child = complete_attempt( parent->subtransaction_start() );
      fail( child->stream_start( options, sql ) );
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
      // Force the server to flush a full chunk before blocking the next row.
      auto stream = tr->stream_start( options, "SELECT repeat('x', 65536) FROM generate_series(1, 3) "
                                               "UNION ALL SELECT 'last' FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      TEST_ASSERT( next( stream ).size() == 2 );
      TEST_ASSERT( !stream.poll_next() );
      TEST_ASSERT( stream.interest().read && !stream.interest().write );
      expect( [ & ] { return tr->rollback_start(); } );
      expect( [ & ] { return tr->try_get_result(); } );
      expect( [ & ] { return tr->execute_start( "SELECT 1" ); } );
      expect( [ & ] { return c.make_cancel_handle(); } );
      expect( [ & ] { c.consume_input(); } );
      TEST_ASSERT( complete_attempt( stream.make_cancel_handle().cancel_start() ) );
      expect< query_canceled >( [ & ] { return next( stream ); } );
      inactive( stream );
      TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_pool( const std::string& info, const session_reset reset )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1, .reset = reset } );
      auto stream = pool->connection()->stream_start( options, "SELECT pg_backend_pid()" );
      const auto chunk = next( stream );
      TEST_ASSERT( ( pool->borrowed() == 1 ) && pool->empty() );
      finish( stream );
      TEST_ASSERT( pool->borrowed() == 0 );
      if( reset == session_reset::preserve ) {
         TEST_ASSERT( pool->empty() );
      }
      else {
         TEST_ASSERT( complete_attempt( pool->connection_start() )->backend_pid() == chunk.as< int >() );
      }
   }

   void check_abandonment( connection& c, connection& other )
   {
      {
         auto stream = c.stream_start( options, "SELECT 42" );
         TEST_ASSERT( next( stream ).as< int >() == 42 );
         stream = other.stream_start( options, "SELECT 1" );
         TEST_ASSERT( !c.is_open() );
      }
      TEST_ASSERT( !other.is_open() );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_submission( *connection::create( info ) );
      check_chunks( *connection::create( info ) );
      check_recovery( *connection::create( info ) );
      check_cancel( *connection::create( info ), *connection::create( info ) );
      check_pool( info, session_reset::preserve );
      check_pool( info, session_reset::discard_all );
      check_abandonment( *connection::create( info ), *connection::create( info ) );
      const auto c = connection::create( info );
      auto copy = c->stream_start( options, "COPY (SELECT 1) TO STDOUT" );
      expect< error >( [ & ] { return next( copy ); } );
      TEST_ASSERT( !c->is_open() );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
