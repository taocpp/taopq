// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"
#include "utils/task.hpp"

#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

struct person
{
   int id;
   std::string name;
};

template<>
inline constexpr bool tao::pq::is_aggregate_result< person > = true;

auto load_person( tao::pq::connection& c ) -> tao::pq::task< person >
{
   const auto r = co_await c.execute_start( "SELECT 42, 'Ada'" );
   co_return r.as< person >();
}

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;
   using internal::expect;

   auto connect( std::string info ) -> task< std::shared_ptr< connection > >
   {
      co_return co_await connection::connect_start( info );
   }

   auto divide( connection& c, int divisor ) -> task< int >
   {
      const auto tr = co_await c.transaction_start();
      std::exception_ptr failure;
      int answer = 0;
      try {
         const auto r = co_await tr->execute_start(
            "SELECT 84 / $1::integer", divisor );
         answer = r.as< int >();
      }
      catch( ... ) {
         failure = std::current_exception();
      }
      if( failure ) {
         try {
            co_await tr->rollback_start();
         }
         catch( ... ) {
            c.close();  // Preserve the work error and discard the session.
         }
         std::rethrow_exception( failure );
      }
      co_await tr->commit_start();
      co_return answer;
   }

   auto prepared_query( connection& c ) -> task< int >
   {
      const auto id = co_await c.prepare_start( "answer", "SELECT $1::integer + $2" );
      const auto description = co_await c.describe_start( id );
      TEST_ASSERT( description.parameters() == 2 );
      const auto tr = co_await c.transaction_start();
      const auto child = co_await tr->subtransaction_start();
      co_await child->rollback_start();
      const auto r = co_await tr->execute_start( id, 19, 23 );
      co_await tr->commit_start();
      co_await c.deallocate_start( id );
      co_return r.as< int >();
   }

   auto checkout( connection_pool& pool ) -> task< int >
   {
      const auto c = co_await pool.connection_start();
      co_return co_await prepared_query( *c );
   }

   auto dispatch( cancel_handle handle ) -> task< void >
   {
      co_await handle.cancel_start();
   }

   auto receive( query_attempt op ) -> task< result >
   {
      co_return co_await std::move( op );
   }

   auto first_field( result rows ) -> task< field >
   {
      co_return rows.at( 0 ).at( 0 );
   }

   auto names( connection& c ) -> task< std::vector< std::string > >
   {
      const auto r = co_await c.execute_start( "VALUES ('Ada'), ('Grace') ORDER BY 1" );
      co_return r.as_container< std::vector< std::string > >();
   }

   auto nested( task< result > child ) -> task< int >
   {
      try {
         const auto r = co_await std::move( child );
         co_return r.as< int >();
      }
      catch( const sql_error& e ) {
         TEST_ASSERT( e.sqlstate == "22012" );
      }
      co_return -1;
   }

   auto hold_query( const connection& c, connection& other )
   {
      // Hold the response back independently of client and server timing.
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17424, $1::integer)", c.backend_pid() );
      return blocker;
   }

   void check_pending( connection& c, connection& other )
   {
      constexpr auto sql = "SELECT 42 FROM pg_advisory_xact_lock(17424, pg_backend_pid())";
      const auto blocker = hold_query( c, other );
      auto query = c.execute_start( sql );
      TEST_ASSERT( !query.poll() );
      const auto interest = query.interest();
      // The parent can take ownership now, but its first poll advances the query.
      auto parent = receive( std::move( query ) );
      blocker->rollback();
      internal::wait_for_interest( interest, PQgetCurrentTimeUSec() + 10'000'000 );
      TEST_ASSERT( complete_attempt( parent ).as< int >() == 42 );

      const auto second = hold_query( c, other );
      auto child = receive( c.execute_start( sql ) );
      TEST_ASSERT( !child.poll() );
      const auto before = child.interest();
      TEST_ASSERT( ( before.socket == c.socket() ) && before.read );
      auto moved = std::move( child );
      expect( [ & ] { return child.interest(); } );  // NOLINT(bugprone-use-after-move)
      const auto after = moved.interest();
      TEST_ASSERT( ( after.socket == before.socket ) && ( after.read == before.read ) && ( after.write == before.write ) );
      second->rollback();
      internal::wait_for_interest( after, PQgetCurrentTimeUSec() + 10'000'000 );
      auto op = nested( std::move( moved ) );
      TEST_ASSERT( complete_attempt( op ) == 42 );
      expect( [ & ] { return op.poll(); } );
      TEST_ASSERT( c.is_idle() );
   }

   auto yielding_query( connection& c ) -> task< result >
   {
      co_await yield();
      auto r = co_await c.execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      co_await yield();
      co_return r;
   }

   void check_yield_and_wait( connection& c, connection& other )
   {
      const auto blocker = hold_query( c, other );
      auto op = nested( yielding_query( c ) );
      TEST_ASSERT( op.poll( stop_on_yield ).yielded() && c.is_idle() );
      expect( [ & ] { return op.interest(); } );
      const auto wait = op.poll( stop_on_yield );
      TEST_ASSERT( wait.waiting() && !wait.yielded() && !wait.completed() );
      TEST_ASSERT( ( op.interest().socket == c.socket() ) && op.interest().read );
      blocker->rollback();

      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      for( ;; ) {
         internal::wait_for_interest( op.interest(), deadline );
         const auto step = op.poll( stop_on_yield );
         if( !step.waiting() ) {
            TEST_ASSERT( step.yielded() );
            break;
         }
      }
      // The child's second yield must discard the previous socket interest.
      expect( [ & ] { return op.interest(); } );
      TEST_ASSERT( c.is_idle() && ( op.poll( stop_on_yield ).value() == 42 ) );

      // An unchanged driver must see only real socket waits.
      TEST_ASSERT( complete_attempt( nested( yielding_query( c ) ) ) == 42 );
   }

   auto receive( query_stream& stream ) -> task< result >
   {
      co_return co_await stream.co_next();
   }

   auto stream_rows( connection& c ) -> task< void >
   {
      auto stream = c.stream_start( { .rows_per_chunk = 2 }, "SELECT generate_series(1, 3) FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      const auto first = co_await stream.co_next();
      TEST_ASSERT( ( first.status() == result_status::tuples_chunk ) && ( first.size() == 2 ) );
      const auto last = co_await stream.co_next();
      TEST_ASSERT( ( last.status() == result_status::tuples_chunk ) && ( last.as< int >() == 3 ) );
      const auto end = co_await stream.co_next();
      TEST_ASSERT( ( end.status() == result_status::tuples_ok ) && end.empty() );
      TEST_ASSERT( ( first[ 0 ].as< int >() == 1 ) && ( first[ 1 ].as< int >() == 2 ) );
   }

   void check_stream_wait( connection& c, connection& other )
   {
      const auto blocker = hold_query( c, other );
      auto op = stream_rows( c );
      TEST_ASSERT( !op.poll() );
      const auto interest = op.interest();
      TEST_ASSERT( ( interest.socket == c.socket() ) && interest.read );
      auto moved = std::move( op );
      blocker->rollback();
      internal::wait_for_interest( moved.interest(), PQgetCurrentTimeUSec() + 10'000'000 );
      TEST_ASSERT( complete_attempt( moved ) );
      TEST_ASSERT( c.is_idle() );
   }

   auto stream_failure( connection& c ) -> task< void >
   {
      constexpr stream_options options{ .rows_per_chunk = 3 };
      auto command = c.stream_start( options, "CREATE TEMP TABLE task_stream (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      const auto created = co_await command.co_next();
      TEST_ASSERT( created.status() == result_status::command_ok );

      // Even a short chunk can precede a deferred constraint violation.
      auto insert = c.stream_start( options, "INSERT INTO task_stream VALUES (1), (1) RETURNING id" );
      const auto chunk = co_await insert.co_next();
      TEST_ASSERT( ( chunk.status() == result_status::tuples_chunk ) && ( chunk.size() == 2 ) );
      try {
         (void)co_await insert.co_next();
         TEST_FAILED;
      }
      catch( const unique_violation& ) {
         TEST_ASSERT( c.is_idle() );
      }

      auto empty = c.stream_start( options, "SELECT id FROM task_stream" );
      const auto end = co_await empty.co_next();
      TEST_ASSERT( ( end.status() == result_status::tuples_ok ) && end.empty() );
   }

   void check_stream_abandonment( connection& c, connection& other )
   {
      const auto blocker = hold_query( c, other );
      auto stream = c.stream_start( { .rows_per_chunk = 1 }, "SELECT 42 FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      {
         auto borrowed = receive( stream );
         TEST_ASSERT( !borrowed.poll() );
      }
      // The caller still owns the pending stream and can resume it.
      blocker->rollback();
      internal::wait_for_interest( stream.interest(), PQgetCurrentTimeUSec() + 10'000'000 );
      TEST_ASSERT( complete_attempt( receive( stream ) ).as< int >() == 42 );
      TEST_ASSERT( complete_attempt( receive( stream ) ).status() == result_status::tuples_ok );
      expect( [ & ] { return complete_attempt( receive( stream ) ); } );

      const auto second = hold_query( c, other );
      {
         auto owned = stream_rows( c );
         TEST_ASSERT( !owned.poll() );
      }
      TEST_ASSERT( !c.is_open() );
      second->rollback();
   }

   auto sum( connection& first, connection& second ) -> task< int >
   {
      const auto a = co_await first.execute_start( "SELECT 19 FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      const auto b = co_await second.execute_start( "SELECT 23 FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      co_return a.as< int >() + b.as< int >();
   }

   void check_socket_switch( connection& first, connection& second, connection& control )
   {
      // The second connection releases the first query before starting its own.
      const auto block_second = hold_query( second, control );
      const auto block_first = hold_query( first, second );
      auto op = sum( first, second );
      TEST_ASSERT( !op.poll() );
      const auto initial = op.interest();
      TEST_ASSERT( ( initial.socket == first.socket() ) && initial.read );

      block_first->rollback();
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !first.is_idle() ) {
         internal::wait_for_interest( op.interest(), deadline );
         TEST_ASSERT( !op.poll() );
      }
      const auto next = op.interest();
      TEST_ASSERT( ( next.socket == second.socket() ) && next.read );

      block_second->rollback();
      internal::wait_for_interest( op.interest(), deadline );
      TEST_ASSERT( complete_attempt( op ) == 42 );
      TEST_ASSERT( first.is_idle() && second.is_idle() );
   }

   auto delayed_value( connection& c, const int moves ) -> task< internal::task_value >
   {
      (void)co_await c.execute_start( "SELECT pg_advisory_xact_lock(17424, pg_backend_pid())" );
      co_return moves;
   }

   void check_extraction( connection& c, connection& other )
   {
      // Fail or allow the single extraction move after a socket wait.
      for( int moves = 0; moves <= 1; ++moves ) {
         const auto blocker = hold_query( c, other );
         auto op = internal::recover_extraction( delayed_value( c, moves ) );
         TEST_ASSERT( !op.poll() );
         blocker->rollback();
         internal::wait_for_interest( op.interest(), PQgetCurrentTimeUSec() + 10'000'000 );
         TEST_ASSERT( complete_attempt( op ) == ( moves == 0 ) );
         TEST_ASSERT( c.is_idle() );
      }
   }

   void check_failure( connection& c, connection& other )
   {
      const auto blocker = hold_query( c, other );
      auto op = nested( receive( c.execute_start( "SELECT 1 / (pg_backend_pid() - pg_backend_pid()) FROM pg_advisory_xact_lock(17424, pg_backend_pid())" ) ) );
      TEST_ASSERT( !op.poll() );
      blocker->rollback();
      internal::wait_for_interest( op.interest(), PQgetCurrentTimeUSec() + 10'000'000 );
      TEST_ASSERT( complete_attempt( op ) == -1 );
      TEST_ASSERT( c.is_idle() );

      auto failing = receive( c.execute_start( "SELECT 1 / 0" ) );
      expect< division_by_zero >( [ & ] { return complete_attempt( failing ); } );
      expect( [ & ] { return failing.interest(); } );
   }

   void check_cancellation( connection& c, connection& other )
   {
      const auto pid = c.backend_pid();
      const auto blocker = hold_query( c, other );
      const auto tr = complete_attempt( c.transaction_start() );
      auto query = tr->execute_start( "SELECT pg_advisory_xact_lock(17424, pg_backend_pid())" );
      auto handle = query.make_cancel_handle();
      auto op = receive( std::move( query ) );
      TEST_ASSERT( !op.poll() && !op.interest().write );

      // Wait until the backend is executing the query before sending cancellation.
      constexpr auto waiting = "SELECT EXISTS (SELECT FROM pg_locks "
                               "WHERE pid=$1 AND locktype='advisory' AND NOT granted)";
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !blocker->execute( waiting, pid ).as< bool >() ) {
         if( PQgetCurrentTimeUSec() >= deadline ) {
            TEST_FAILED;
         }
      }
      TEST_ASSERT( complete_attempt( dispatch( std::move( handle ) ) ) );
      internal::wait_for_interest( op.interest(), deadline );
      try {
         (void)complete_attempt( op );
         TEST_FAILED;
      }
      catch( const query_canceled& e ) {
         TEST_ASSERT( e.sqlstate == "57014" );
      }
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
      TEST_ASSERT( c.is_idle() );
      TEST_ASSERT( complete_attempt( c.execute_start( "SELECT pg_backend_pid()" ) ).as< int >() == pid );
      blocker->rollback();
   }

   void check_interest_failure( connection& c, connection& other )
   {
      const auto blocker = hold_query( c, other );
      auto op = nested( yielding_query( c ) );
      TEST_ASSERT( !op.poll() );
      TEST_ASSERT( op.interest().socket == c.socket() );
      c.close();
      // A failed observation leaves the child pending until poll() reports the failure.
      expect< connection_error >( [ & ] { return op.interest(); } );
      expect< connection_error >( [ & ] { return op.interest(); } );
      expect< connection_error >( [ & ] { return op.poll(); } );
      expect( [ & ] { return op.interest(); } );
      expect( [ & ] { return op.poll(); } );
      blocker->rollback();
   }

   void check_abandonment( connection& c, connection& other )
   {
      const auto blocker = hold_query( c, other );
      {
         auto op = nested( receive( c.execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17424, pg_backend_pid())" ) ) );
         TEST_ASSERT( !op.poll() );
      }
      TEST_ASSERT( !c.is_open() );
      blocker->rollback();
   }

   auto finish( transaction_finish_attempt op ) -> task< void >
   {
      co_await std::move( op );
   }

   void check_commit_outcome( connection& c )
   {
      const auto tr = c.transaction();
      auto op = finish( tr->commit_start() );
      c.close();
      expect< transaction_outcome_unknown >( [ & ] { return op.poll(); } );
      expect( [ & ] { return op.poll(); } );
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto c = complete_attempt( connect( info ) );
      const auto other = connection::create( info );
      c->set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      expect< division_by_zero >( [ & ] { return complete_attempt( divide( *c, 0 ) ); } );
      TEST_ASSERT( c->is_idle() );
      TEST_ASSERT( complete_attempt( divide( *c, 2 ) ) == 42 );
      TEST_ASSERT( complete_attempt( prepared_query( *c ) ) == 42 );
      TEST_ASSERT( complete_attempt( names( *c ) ) == std::vector< std::string >{ "Ada", "Grace" } );
      const auto p = complete_attempt( load_person( *c ) );
      TEST_ASSERT( ( p.id == 42 ) && ( p.name == "Ada" ) );
      {
         const auto r = complete_attempt( receive( c->execute_start( "SELECT 'hello'::text" ) ) );
         TEST_ASSERT( r.as< std::string_view >() == "hello" );
         // The frame and its copy of r are gone when the caller uses the field.
         const auto f = complete_attempt( first_field( r ) );
         TEST_ASSERT( ( f.view() == "hello" ) && ( f.get() == r.get( 0, 0 ) ) );
      }
      const auto pool = connection_pool::create( info );
      auto op = checkout( *pool );
      TEST_ASSERT( complete_attempt( op ) == 42 );
      TEST_ASSERT( pool->statistics().idle == 1 );
      check_pending( *c, *other );
      check_yield_and_wait( *c, *other );
      check_stream_wait( *c, *other );
      TEST_ASSERT( complete_attempt( stream_failure( *c ) ) );
      check_stream_abandonment( *connection::create( info ), *other );
      check_socket_switch( *c, *other, *connection::create( info ) );
      check_extraction( *c, *other );
      check_failure( *c, *other );
      check_cancellation( *c, *other );
      check_interest_failure( *connection::create( info ), *other );
      check_abandonment( *c, *other );
      check_commit_outcome( *connection::create( info ) );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
