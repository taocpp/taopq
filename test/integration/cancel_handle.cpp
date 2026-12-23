// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/cancel_handle.hpp>

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <concepts>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using namespace std::chrono_literals;

   static_assert( !std::default_initializable< cancel_handle > );
   static_assert( !std::is_copy_constructible_v< cancel_handle > );
   static_assert( !std::is_copy_assignable_v< cancel_handle > );
   static_assert( std::is_nothrow_move_constructible_v< cancel_handle > );
   static_assert( std::is_nothrow_move_assignable_v< cancel_handle > );
   static_assert( std::is_nothrow_destructible_v< cancel_handle > );

   static_assert( !std::default_initializable< cancel_attempt > );
   static_assert( !std::is_copy_constructible_v< cancel_attempt > );
   static_assert( !std::is_copy_assignable_v< cancel_attempt > );
   static_assert( std::is_nothrow_move_constructible_v< cancel_attempt > );
   static_assert( std::is_nothrow_move_assignable_v< cancel_attempt > );
   static_assert( std::is_nothrow_destructible_v< cancel_attempt > );

   constexpr auto sleep_sql = "SELECT pg_sleep(15)";

   template< typename E >
   void expect_exception( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const E& ) {
      }
   }

   void check_inactive( cancel_attempt& attempt )
   {
      expect_exception< std::logic_error >( [ & ] { (void)attempt.socket(); } );
      expect_exception< std::logic_error >( [ & ] { (void)attempt.wait_for_write(); } );
      expect_exception< std::logic_error >( [ & ] { (void)attempt.poll(); } );
   }

   void finish( cancel_attempt& attempt )
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      do {
         const auto fd = attempt.socket();
         const bool write = attempt.wait_for_write();
         TEST_ASSERT( fd >= 0 );
         TEST_ASSERT( PQgetCurrentTimeUSec() < deadline );
         TEST_ASSERT( PQsocketPoll( fd, !write, write, deadline ) == 1 );
      } while( !attempt.poll() );
      check_inactive( attempt );
   }

   void dispatch_nonblocking( cancel_handle& handle )
   {
      auto attempt = handle.cancel_start();
      expect_exception< std::logic_error >( [ & ] { handle.cancel(); } );
      expect_exception< std::logic_error >( [ & ] { (void)handle.cancel_start(); } );
      TEST_ASSERT( attempt.wait_for_write() );
      const auto fd = attempt.socket();
      auto moved = std::move( attempt );
      check_inactive( attempt );
      TEST_ASSERT( moved.socket() == fd );
      finish( moved );
   }

   void check_lifetime( const std::string& info )
   {
      auto c = connection::create( info );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.cancel.before = []( const connection& ) { TEST_FAILED; };
      c->set_log_handler( logger );
      auto first = c->make_cancel_handle();
      auto second = std::move( first );
      expect_exception< std::logic_error >( [ & ] { first.cancel(); } );
      expect_exception< std::logic_error >( [ & ] { (void)first.cancel_start(); } );
      auto third = c->make_cancel_handle();
      third = std::move( second );
      expect_exception< std::logic_error >( [ & ] { second.cancel(); } );
      third.cancel();
      expect_exception< std::logic_error >( [ & ] { third.cancel(); } );
      expect_exception< std::logic_error >( [ & ] { (void)third.cancel_start(); } );

      auto nonblocking = c->make_cancel_handle();
      auto late = c->make_cancel_handle();
      const auto result = c->execute( "SELECT 42" );
      late.cancel();
      TEST_ASSERT( result.as< int >() == 42 );
      c->set_poll_callback( []( int, bool, int ) -> poll::status { TEST_FAILED; } );
      dispatch_nonblocking( nonblocking );
      auto expired = c->make_cancel_handle();
      c.reset();
      expect_exception< std::logic_error >( [ & ] { expired.cancel(); } );

      c = connection::create( info );
      c->set_poll_callback( []( int, bool, int ) { return poll::status::timeout; } );
      expect_exception< timeout_reached >( [ & ] { c->execute( "SELECT pg_sleep(1)" ); } );
      TEST_ASSERT( !c->is_open() );
      expect_exception< connection_error >( [ & ] { (void)c->make_cancel_handle(); } );
   }

   void check_pool( const std::string& info )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1 } );
      auto c = pool->connection();
      const auto* raw = c->underlying_raw_ptr();
      auto idle = c->make_cancel_handle();
      auto expired = c->make_cancel_handle();
      auto stale = c->make_cancel_handle();
      c.reset();
      TEST_ASSERT( pool->size() == 1 );
      expect_exception< std::logic_error >( [ & ] { idle.cancel(); } );
      expect_exception< std::logic_error >( [ & ] { (void)expired.cancel_start(); } );
      c = pool->connection();
      TEST_ASSERT( c->underlying_raw_ptr() == raw );
      expect_exception< std::logic_error >( [ & ] { stale.cancel(); } );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_attempt_pool( const std::string& info )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 2 } );
      {
         auto first = pool->connection()->make_cancel_handle().cancel_start();
         TEST_ASSERT( pool->statistics().borrowed == 1 );
         auto second = pool->connection()->make_cancel_handle().cancel_start();
         TEST_ASSERT( pool->statistics().borrowed == 2 );
         const auto fd = second.socket();
         first = std::move( second );
         check_inactive( second );
         TEST_ASSERT( first.socket() == fd );
         TEST_ASSERT( pool->statistics().borrowed == 1 );
         finish( first );
         TEST_ASSERT( pool->statistics().borrowed == 0 );
         TEST_ASSERT( pool->size() == 2 );
      }
      {
         const auto abandoned = pool->connection()->make_cancel_handle().cancel_start();
         TEST_ASSERT( abandoned.wait_for_write() );
         TEST_ASSERT( pool->statistics().borrowed == 1 );
      }
      TEST_ASSERT( pool->statistics().borrowed == 0 );
      TEST_ASSERT( pool->size() == 2 );
   }

   void check_cancellation( connection& target, connection& observer, const auto& dispatch )
   {
      const auto pid = target.backend_pid();
      const auto cancel_during = [ & ]( const auto& operation ) {
         auto worker = std::async( std::launch::async, [ &observer, &dispatch, pid, handle = target.make_cancel_handle() ]() mutable {
            // Wait for this backend to actually enter pg_sleep, even in a pipeline.
            const auto deadline = std::chrono::steady_clock::now() + 10s;
            while( !observer.execute( "SELECT EXISTS (SELECT FROM pg_stat_activity WHERE pid = $1 AND state = 'active' AND wait_event = 'PgSleep')", pid ).as< bool >() ) {
               TEST_ASSERT( std::chrono::steady_clock::now() < deadline );
               std::this_thread::sleep_for( 5ms );
            }
            dispatch( handle );
            expect_exception< std::logic_error >( [ & ] { handle.cancel(); } );
         } );
         try {
            operation();
         }
         catch( const query_canceled& e ) {
            worker.get();
            TEST_ASSERT( e.sqlstate == "57014" );
            return;
         }
         worker.get();
         TEST_FAILED;
      };

      cancel_during( [ & ] { target.execute( sleep_sql ); } );
      TEST_ASSERT( target.is_idle() );
      TEST_ASSERT( target.execute( "SELECT 1" ).as< int >() == 1 );

      const auto tr = target.transaction();
      const auto child = tr->subtransaction();
      child->send( sleep_sql );
      cancel_during( [ & ] { (void)child->get_result(); } );
      TEST_ASSERT( target.transaction_status() == transaction_status::error );
      child->rollback();
      TEST_ASSERT( tr->execute( "SELECT 2" ).as< int >() == 2 );
      cancel_during( [ & ] { tr->execute( sleep_sql ); } );
      TEST_ASSERT( target.transaction_status() == transaction_status::error );
      tr->rollback();
      TEST_ASSERT( target.is_idle() );

      const auto pl = target.pipeline();
      pl->send( sleep_sql );
      pl->send( "SELECT 3" );
      pl->sync();
      cancel_during( [ & ] { (void)pl->get_result(); } );
      TEST_ASSERT( pl->get_result().status() == result_status::pipeline_aborted );
      pl->consume_sync();
      pl->finish();
      TEST_ASSERT( target.execute( "SELECT 4" ).as< int >() == 4 );
   }

   void run()
   {
      const auto info = internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      check_lifetime( info );
      check_pool( info );
      check_attempt_pool( info );
      const auto target = connection::create( info );
      const auto observer = connection::create( info );
      check_cancellation( *target, *observer, []( cancel_handle& handle ) { handle.cancel(); } );
      check_cancellation( *target, *observer, dispatch_nonblocking );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
