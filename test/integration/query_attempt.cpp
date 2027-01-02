// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;
   using internal::expect;

   static_assert( internal::valid_attempt< query_attempt > );
   static_assert( std::is_same_v< decltype( std::declval< query_attempt& >().poll() ), std::optional< result > > );

   void inactive( query_attempt& attempt )
   {
      expect( [ & ] { return attempt.poll(); } );
      expect( [ & ] { return attempt.interest(); } );
      expect( [ & ] { return attempt.make_cancel_handle(); } );
   }

   void forbid_wait( connection& c )
   {
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
   }

   void check_reuse( connection& c )
   {
      TEST_ASSERT( c.is_idle() );
      TEST_ASSERT( complete_attempt( c.execute_start( "SELECT 42" ) ).as< int >() == 42 );
   }

   void check_submission( connection& c )
   {
      const auto id = c.prepare( "sum_values", "SELECT $1::integer + $2" );
      forbid_wait( c );
      auto query = c.execute_start( id, parameter( 19 ), 23 );
      TEST_ASSERT( complete_attempt( query ).as< int >() == 42 );
      inactive( query );
      TEST_ASSERT( complete_attempt( c.execute_start( "SELECT 1 WHERE false" ) ).empty() );

      const auto tr = c.direct();
      expect< std::invalid_argument >( [ & ] { return tr->execute_start( "SELECT $1", std::string( "a\0b", 3 ) ); } );
      TEST_ASSERT( complete_attempt( tr->execute_start( "SELECT 7" ) ).as< int >() == 7 );
      const auto pl = tr->pipeline();
      expect( [ & ] { return tr->execute_start( "SELECT 1" ); } );
      pl->finish();
   }

   auto acquire_lock( connection& other, const int pid )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17423, $1::integer)", pid );
      return blocker;
   }

   void check_pending( connection& c, connection& other )
   {
      // Hold the response back independently of client and server timing.
      const auto blocker = acquire_lock( other, c.backend_pid() );
      const auto tr = c.direct();
      forbid_wait( c );
      auto query = tr->execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17423, pg_backend_pid())" );
      TEST_ASSERT( !query.poll() );
      const auto interest = query.interest();
      TEST_ASSERT( ( interest.socket == c.socket() ) && interest.read && !interest.write );
      expect( [ & ] { return c.make_cancel_handle(); } );
      (void)std::as_const( query ).make_cancel_handle();
      const auto after = query.interest();
      TEST_ASSERT( ( after.socket == interest.socket ) && ( after.read == interest.read ) && ( after.write == interest.write ) );
      expect( [ & ] { return c.try_flush(); } );
      expect( [ & ] { c.consume_input(); } );
      expect( [ & ] { tr->send( "SELECT 2" ); } );
      TEST_ASSERT( !tr->has_pending_result() );
      expect( [ & ] { return tr->try_get_result(); } );
      expect( [ & ] { return tr->execute_start( "SELECT 3" ); } );
      expect( [ & ] { return tr->rollback_start(); } );

      auto moved = std::move( query );
      inactive( query );
      bool checked = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.is_busy.before = [ & ]( const auto& ) {
         expect( [ & ] { return moved.poll(); } );
         expect( [ & ] { return moved.make_cancel_handle(); } );
         checked = true;
      };
      c.set_log_handler( logger );
      blocker->rollback();
      TEST_ASSERT( complete_attempt( moved ).as< int >() == 42 );
      c.reset_log_handler();
      TEST_ASSERT( checked );
      inactive( moved );
   }

   constexpr auto blocked_statement = "SELECT pg_advisory_xact_lock(17423, pg_backend_pid())";

   void wait_for_lock( query_attempt& query, transaction& blocker, const int pid )
   {
      using namespace std::chrono_literals;

      TEST_ASSERT( !query.poll() );
      TEST_ASSERT( !query.interest().write );

      // A pending poll alone does not mean the backend has started the query.
      constexpr auto waiting = "SELECT EXISTS (SELECT FROM pg_locks "
                               "WHERE pid=$1 AND locktype='advisory' AND NOT granted)";
      const auto deadline = std::chrono::steady_clock::now() + 10s;
      while( !blocker.execute( waiting, pid ).as< bool >() ) {
         if( std::chrono::steady_clock::now() >= deadline ) {
            TEST_FAILED;
         }
      }
   }

   void expect_cancellation( query_attempt& query )
   {
      try {
         complete_attempt( query );
         TEST_FAILED;
      }
      catch( const query_canceled& e ) {
         TEST_ASSERT( e.sqlstate == "57014" );
      }
      inactive( query );
   }

   void check_cancellation( connection& c, connection& other )
   {
      const auto pid = c.backend_pid();
      const auto blocker = acquire_lock( other, pid );
      forbid_wait( c );

      // The synchronous deadline must not govern submission, polling or recovery.
      const auto expired = std::chrono::steady_clock::now();
      c.set_deadline( expired );

      const auto cancel = [ & ]( query_attempt query ) {
         wait_for_lock( query, *blocker, pid );
         TEST_ASSERT( complete_attempt( query.make_cancel_handle().cancel_start() ) );
         expect_cancellation( query );
      };

      cancel( c.execute_start( blocked_statement ) );
      check_reuse( c );

      const auto tr = complete_attempt( c.transaction_start() );
      cancel( tr->execute_start( blocked_statement ) );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
      check_reuse( c );

      const auto parent = complete_attempt( c.transaction_start() );
      const auto child = complete_attempt( parent->subtransaction_start() );
      cancel( child->execute_start( blocked_statement ) );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      TEST_ASSERT( complete_attempt( child->rollback_start() ) );
      TEST_ASSERT( c.transaction_status() == transaction_status::in_transaction );
      TEST_ASSERT( complete_attempt( parent->execute_start( "SELECT 42" ) ).as< int >() == 42 );
      TEST_ASSERT( complete_attempt( parent->commit_start() ) );
      TEST_ASSERT( c.is_idle() );
      TEST_ASSERT( c.deadline() == expired );
   }

   void check_statement_timeout( connection& c )
   {
      forbid_wait( c );
      const auto tr = complete_attempt( c.transaction_start() );
      complete_attempt( tr->execute_start( "SET LOCAL statement_timeout = '100ms'" ) );

      // PostgreSQL raises the same SQLSTATE without a client cancellation request.
      auto query = tr->execute_start( "SELECT pg_sleep(30)" );
      expect_cancellation( query );
      TEST_ASSERT( c.is_open() && ( c.transaction_status() == transaction_status::error ) );
      TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
      check_reuse( c );
   }

   void check_pool_cancellation( connection_pool& pool, connection& other )
   {
      const auto pid = pool.connection()->backend_pid();

      const auto check_retained = [ & ] {
         const auto pending = pool.statistics();
         TEST_ASSERT( ( pending.borrowed == 1 ) && ( pending.idle == 0 ) );
         expect< pool_exhausted >( [ & ] { return pool.connection(); } );
      };

      const auto check_returned = [ & ] {
         const auto finished = pool.statistics();
         TEST_ASSERT( ( finished.borrowed == 0 ) && ( finished.idle == 1 ) );
         const auto c = pool.connection();
         TEST_ASSERT( c->backend_pid() == pid );
         check_reuse( *c );
      };

      // Dispatch finishes first. Only the query keeps the checkout alive.
      {
         const auto blocker = acquire_lock( other, pid );
         auto query = pool.connection()->execute_start( blocked_statement );
         wait_for_lock( query, *blocker, pid );
         check_retained();
         auto cancel = query.make_cancel_handle().cancel_start();
         check_retained();
         TEST_ASSERT( complete_attempt( cancel ) );
         check_retained();
         expect_cancellation( query );
         check_returned();
      }

      // Finish the query first by deferring cancellation polling. Either server
      // outcome is valid, but the pending dispatch must still own the checkout.
      {
         auto query = pool.connection()->execute_start( "SELECT 42" );
         auto cancel = query.make_cancel_handle().cancel_start();
         check_retained();
         try {
            TEST_ASSERT( complete_attempt( query ).as< int >() == 42 );
         }
         catch( const query_canceled& e ) {
            TEST_ASSERT( e.sqlstate == "57014" );
         }
         inactive( query );
         check_retained();
         TEST_ASSERT( complete_attempt( cancel ) );
         check_returned();
      }

      // Abandoning the query closes the session while dispatch still holds it.
      {
         auto c = pool.connection();
         const std::weak_ptr< connection > checkout = c;
         std::optional query{ c->execute_start( "SELECT 42" ) };
         c.reset();
         auto cancel = query->make_cancel_handle().cancel_start();
         TEST_ASSERT( !cancel.poll() && cancel.interest().write );
         query.reset();
         check_retained();
         const auto closed = checkout.lock();
         TEST_ASSERT( closed && !closed->is_open() );
      }
      TEST_ASSERT( pool.statistics().total() == 0 );
      TEST_ASSERT( complete_attempt( pool.connection()->execute_start( "SELECT 42" ) ).as< int >() == 42 );
   }

   void check_recovery( connection& c )
   {
      {
         const auto tr = c.direct();
         tr->send( "SELECT 8" );
         expect( [ & ] { return tr->execute_start( "SELECT 9" ); } );
         TEST_ASSERT( tr->get_result().as< int >() == 8 );
      }

      // The command can succeed before the server checks the constraint.
      c.execute( "CREATE TEMP TABLE deferred_query (i integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      auto insert = c.execute_start( "INSERT INTO deferred_query VALUES (1), (1)" );
      try {
         complete_attempt( insert );
         TEST_FAILED;
      }
      catch( const unique_violation& e ) {
         TEST_ASSERT( e.sqlstate == "23505" );
         TEST_ASSERT( e.diagnostics.table_name == "deferred_query" );
      }
      inactive( insert );
      const auto tr = complete_attempt( c.transaction_start() );
      auto child = complete_attempt( tr->subtransaction_start() );
      expect< division_by_zero >( [ & ] { return complete_attempt( child->execute_start( "SELECT 1/0" ) ); } );
      complete_attempt( child->rollback_start() );
      TEST_ASSERT( complete_attempt( tr->execute_start( "SELECT 42" ) ).as< int >() == 42 );
      complete_attempt( tr->commit_start() );
   }

   void check_lifetime( connection_pool& pool )
   {
      auto query = pool.connection()->execute_start( "SELECT 42" );
      TEST_ASSERT( pool.statistics().borrowed == 1 );
      auto handle = query.make_cancel_handle();
      const auto answer = complete_attempt( query );
      const auto after_success = pool.statistics();
      TEST_ASSERT( ( after_success.borrowed == 0 ) && ( after_success.idle == 1 ) );
      TEST_ASSERT( answer.as< int >() == 42 );
      expect( [ & ] { return handle.cancel_start(); } );
      auto failed = pool.connection()->execute_start( "SELECT 1/0" );
      expect< division_by_zero >( [ & ] { return complete_attempt( failed ); } );
      const auto after_failure = pool.statistics();
      TEST_ASSERT( ( after_failure.borrowed == 0 ) && ( after_failure.idle == 1 ) );
      {
         auto abandoned = pool.connection()->execute_start( "SELECT 1" );
         abandoned = pool.connection()->execute_start( "SELECT 2" );
         TEST_ASSERT( pool.statistics().borrowed == 1 );
      }
      TEST_ASSERT( pool.statistics().total() == 0 );
   }

   void check_last_owner( connection& c )
   {
      auto tr = c.transaction();
      forbid_wait( c );
      auto query = tr->execute_start( "SELECT 42" );
      tr.reset();
      TEST_ASSERT( c.is_open() );
      TEST_ASSERT( complete_attempt( query ).as< int >() == 42 );
      // Releasing the last transaction owner must not wait for rollback.
      TEST_ASSERT( !c.is_open() );
   }

   void check_copy( connection& c )
   {
      auto query = c.execute_start( "COPY (SELECT 1) TO STDOUT" );
      expect< error >( [ & ] { return complete_attempt( query ); } );
      TEST_ASSERT( !c.is_open() );
      inactive( query );
   }

   void check_closed( connection& c )
   {
      auto query = c.execute_start( "SELECT 1" );
      c.close();
      expect< connection_error >( [ & ] { return query.make_cancel_handle(); } );
      expect< connection_error >( [ & ] { return query.poll(); } );
      inactive( query );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_submission( *connection::create( info ) );
      check_pending( *connection::create( info ), *connection::create( info ) );
      check_cancellation( *connection::create( info ), *connection::create( info ) );
      check_statement_timeout( *connection::create( info ) );
      check_pool_cancellation( *connection_pool::create( info, { .max_connections = 1 } ), *connection::create( info ) );
      check_recovery( *connection::create( info ) );
      check_lifetime( *connection_pool::create( info ) );
      check_last_owner( *connection::create( info ) );
      check_copy( *connection::create( info ) );
      check_closed( *connection::create( info ) );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
