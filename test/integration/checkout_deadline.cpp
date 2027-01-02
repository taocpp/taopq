// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/connection_parameters.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <tao/pq.hpp>
#include <tao/pq/internal/poll.hpp>

namespace
{
   using namespace tao::pq;
   using namespace std::chrono_literals;
   using std::chrono::steady_clock;
   using time_point = steady_clock::time_point;
   constexpr auto expired = time_point::min();

   enum class fault
   {
      none,
      interrupt,
      timeout,
      capped
   };

   fault next_wait = fault::none;
   int waits = 0;
}  // namespace

namespace tao::pq::internal
{
   // Only the test target's connection_attempt.cpp calls this forwarding function.
   auto taopq_test_poll_connect( const socket_interest interest, const int ms ) -> poll::status
   {
      TEST_ASSERT( ( interest.socket >= 0 ) && ( interest.read != interest.write ) && ( ms > 0 ) );
      ++waits;
      switch( std::exchange( next_wait, fault::none ) ) {
         case fault::interrupt:
            TEST_ASSERT( interest.write );
            return poll::status::again;
         case fault::timeout:
            return poll::status::timeout;
         case fault::capped:
            TEST_ASSERT( ms == std::numeric_limits< int >::max() );
            return poll::status::timeout;
         case fault::none:
            return poll_connect( interest, ms );
      }
      std::unreachable();
   }
}  // namespace tao::pq::internal

namespace
{
   template< typename Exception >
   void reject( const auto& operation )
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const Exception& ) {
         return;
      }
   }

   void check_establishment( const std::string& info )
   {
      const auto parameters = internal::test_parameters( info );
      reject< timeout_reached >( [ & ] { return connection::create( info, expired ); } );
      reject< timeout_reached >( [] { return connection::create( "x\0y", expired ); } );
      reject< timeout_reached >( [ & ] { return connection::create( parameters, expired ); } );
      reject< timeout_reached >( [] { return connection::create( { { "dbname", "invalid" } }, expired ); } );
      TEST_ASSERT( waits == 0 );

      const auto deadline = steady_clock::now() + 1min;
      next_wait = fault::interrupt;
      const auto storage = info + " taopq_unknown_option=1";
      const auto c = connection::create( std::string_view( storage ).substr( 0, info.size() ), deadline );
      TEST_ASSERT( ( waits > 1 ) && ( c->deadline() == deadline ) && !c->timeout() );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );
      c->reset_deadline();
      TEST_ASSERT( !c->deadline() );

      next_wait = fault::capped;
      const auto other = connection::create( parameters, time_point::max() );
      TEST_ASSERT( ( next_wait == fault::none ) && ( other->deadline() == time_point::max() ) );
      TEST_ASSERT( other->database() == c->database() );
      next_wait = fault::timeout;
      reject< timeout_reached >( [ & ] { return connection::create( info, deadline ); } );
      TEST_ASSERT( next_wait == fault::none );
      reject< connection_error >( [ & ] { return connection::create( { { "taopq_unknown_option", "1" } }, deadline ); } );
      reject< std::invalid_argument >( [ & ] { return connection::create( info + '\0', deadline ); } );
      auto invalid = parameters;
      invalid.add( "client_encoding", "LATIN1" );
      reject< connection_error >( [ & ] { return connection::create( invalid, deadline ); } );
   }

   void check_pool( const std::string& info )
   {
      int changes = 0;
      int failures = 0;
      int creates = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.create.before = [ & ]( const auto& ) { ++creates; };
      logger->connection_pool.create_failed = [ & ]( const auto& p ) {
         TEST_ASSERT( p.statistics().total() == 0 );
         ++failures;
      };
      logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      const auto pool = connection_pool::create( internal::test_parameters( info ), { .max_connections = 1, .on_change = [ & ] { ++changes; } } );
      pool->set_log_handler( logger );
      pool->set_timeout( 5s );
      pool->set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      reject< timeout_reached >( [ & ] { return pool->connection( expired ); } );
      TEST_ASSERT( ( changes == 0 ) && ( creates == 0 ) );
      const auto deadline = steady_clock::now() + 1min;
      next_wait = fault::timeout;
      reject< timeout_reached >( [ & ] { return pool->connection( deadline ); } );
      TEST_ASSERT( ( failures == 1 ) && ( changes == 1 ) && ( pool->statistics().total() == 0 ) );
      auto c = pool->connection( deadline );
      TEST_ASSERT( ( c->deadline() == deadline ) && ( c->timeout() == 5s ) );
      const auto pid = c->backend_pid();
      reject< pool_exhausted >( [ & ] { return pool->connection( deadline ); } );
      reject< timeout_reached >( [ & ] { return pool->connection( expired ); } );
      c.reset();
      const auto before = changes;
      const auto previous_waits = waits;
      reject< timeout_reached >( [ & ] { return pool->connection( expired ); } );
      TEST_ASSERT( ( changes == before ) && ( pool->statistics().idle == 1 ) );
      c = pool->connection( time_point::max() );
      TEST_ASSERT( ( c->deadline() == time_point::max() ) && ( c->backend_pid() == pid ) );
      c.reset();
      c = pool->connection();
      TEST_ASSERT( !c->deadline() && ( c->backend_pid() == pid ) );
      TEST_ASSERT( ( creates == 2 ) && ( waits == previous_waits ) );
   }

   void check_addition( const std::string& info )
   {
      const auto deadline = steady_clock::now() + 1min;
      int changes = 0;
      int failures = 0;
      int initialized = 0;
      connection_pool_options options;
      options.max_connections = 1;
      options.max_idle_connections = 1;
      options.on_change = [ & ] { ++changes; };
      options.initialize = [ & ]( connection& c ) {
         ++initialized;
         TEST_ASSERT( c.deadline() == deadline );
         c.set_deadline( time_point::max() );
         TEST_ASSERT( c.deadline() == deadline );
         c.set_deadline( expired );
         reject< timeout_reached >( [ & ] { c.execute( "SELECT 1" ); } );
         c.reset_deadline();
         TEST_ASSERT( c.deadline() == deadline );
         c.execute( "SET application_name = 'taopq_addition'" );
      };
      const auto pool = connection_pool::create( internal::test_parameters( info ), options );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.create_failed = [ & ]( const auto& p ) {
         TEST_ASSERT( p.statistics().total() == 0 );
         ++failures;
      };
      pool->set_log_handler( logger );
      reject< timeout_reached >( [ & ] { return pool->add_connection( expired ); } );
      TEST_ASSERT( ( changes == 0 ) && ( failures == 0 ) );

      next_wait = fault::timeout;
      reject< timeout_reached >( [ & ] { return pool->add_connection( deadline ); } );
      TEST_ASSERT( ( next_wait == fault::none ) && ( initialized == 0 ) );
      TEST_ASSERT( ( changes == 1 ) && ( failures == 1 ) );

      // The failed addition released both the creation and idle reservations.
      TEST_ASSERT( pool->add_connection( deadline ) );
      TEST_ASSERT( !pool->add_connection( deadline ) );
      reject< timeout_reached >( [ & ] { return pool->add_connection( expired ); } );
      TEST_ASSERT( ( changes == 2 ) && ( failures == 1 ) && ( initialized == 1 ) );
      const auto c = pool->try_borrow_idle();
      TEST_ASSERT( c && !c->deadline() );
      TEST_ASSERT( c->parameter_status( "application_name" ) == "taopq_addition" );
   }

   void check_addition_completion( const std::string& info )
   {
      auto deadline = steady_clock::now() + 1s;
      bool delay_validation = true;
      int created = 0;
      connection_pool_options options;
      options.max_connections = 1;
      options.max_idle_connections = 1;
      options.validate = [ & ]( const connection& c ) {
         if( created != 0 ) {
            // Idle validation runs before the next checkout applies its own settings.
            TEST_ASSERT( !c.deadline() );
         }
         if( delay_validation ) {
            TEST_ASSERT( c.deadline() == deadline );
            std::this_thread::sleep_until( deadline );
            delay_validation = false;
         }
         return true;
      };
      const auto pool = connection_pool::create( info, options );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.create.result = [ & ]( const auto&, const auto& ) {
         ++created;
         std::this_thread::sleep_until( deadline );
      };
      pool->set_log_handler( logger );

      // Validation counts against the deadline. Reporting success does not.
      reject< timeout_reached >( [ & ] { return pool->add_connection( deadline ); } );
      TEST_ASSERT( !delay_validation && ( created == 0 ) && ( pool->statistics().total() == 0 ) );
      deadline = steady_clock::now() + 1s;
      TEST_ASSERT( pool->add_connection( deadline ) );
      TEST_ASSERT( ( created == 1 ) && ( pool->statistics().idle == 1 ) );
      TEST_ASSERT( pool->try_borrow_idle() );
   }

   void check_initialization( const std::string& info )
   {
      int initialized = 0;
      auto deadline = steady_clock::now() + 1min;
      const auto pool = connection_pool::create( info, { .initialize = [ & ]( connection& c ) {
                                                           ++initialized;
                                                           TEST_ASSERT( ( c.deadline() == deadline ) && ( c.timeout() == 1h ) );
                                                           c.set_timeout( 2h );
                                                           c.set_deadline( time_point::max() );
                                                           TEST_ASSERT( c.deadline() == deadline );
                                                           c.set_deadline( expired );
                                                           reject< timeout_reached >( [ & ] { c.execute( "SELECT 1" ); } );
                                                           c.reset_deadline();
                                                           TEST_ASSERT( c.deadline() == deadline );
                                                           TEST_ASSERT( c.execute( "SELECT 1" ).as< int >() == 1 );
                                                           c.set_deadline( expired );
                                                        },
                                                         .reset = session_reset::discard_all } );
      const auto logger = std::make_shared< tao::pq::log >();
      int results = 0;
      logger->connection.get_result.before = [ & ]( const auto&, const auto end ) {
         TEST_ASSERT( end == deadline );
         ++results;
      };
      pool->set_log_handler( logger );
      pool->set_timeout( 1h );
      auto c = pool->connection( deadline );
      const auto pid = c->backend_pid();
      TEST_ASSERT( ( initialized == 1 ) && ( c->deadline() == deadline ) && ( c->timeout() == 2h ) && ( results == 2 ) );
      c.reset();
      deadline += 1min;
      c = pool->connection( deadline );
      TEST_ASSERT( ( c->backend_pid() == pid ) && ( c->deadline() == deadline ) );
      TEST_ASSERT( ( initialized == 2 ) && ( c->timeout() == 2h ) && ( results == 6 ) );
      c->reset_deadline();
      TEST_ASSERT( !c->deadline() );
      c->set_deadline( time_point::max() );
      TEST_ASSERT( c->deadline() == time_point::max() );
   }

   void check_expiry( const std::string& info )
   {
      bool delay = true;
      const auto pool = connection_pool::create( info, { .initialize = [ & ]( connection& c ) {
                                                           if( delay ) {
                                                              c.reset_deadline();
                                                              TEST_ASSERT( c.deadline() );
                                                              std::this_thread::sleep_until( *c.deadline() );
                                                           }
                                                        },
                                                         .max_connections = 1,
                                                         .reset = session_reset::discard_all } );
      bool failed = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.create_failed = [ & ]( const auto& p ) {
         TEST_ASSERT( p.statistics().total() == 0 );
         failed = true;
      };
      pool->set_log_handler( logger );
      reject< timeout_reached >( [ & ] { return pool->connection( steady_clock::now() + 100ms ); } );
      TEST_ASSERT( failed && ( pool->statistics().total() == 0 ) );
      delay = false;
      TEST_ASSERT( pool->connection()->is_idle() );
      bool reset_failed = false;
      logger->connection_pool.reset_failed = [ & ]( const auto& p ) {
         TEST_ASSERT( p.statistics().total() == 0 );
         reset_failed = true;
      };
      pool->set_poll_callback( []( auto, auto ms ) {
         TEST_ASSERT( ( ms > 0ms ) && ( ms <= 1min ) );
         return poll::status::timeout;
      } );
      reject< timeout_reached >( [ & ] { return pool->connection( steady_clock::now() + 1min ); } );
      TEST_ASSERT( reset_failed && ( pool->statistics().total() == 0 ) );
      pool->reset_poll_callback();
      TEST_ASSERT( pool->connection( time_point::max() )->is_idle() );
   }

   void check_validation( const std::string& info )
   {
      // Expiry while rejecting an idle candidate must stop the search before
      // another entry is removed or a replacement is opened.
      auto deadline = time_point::max();
      int rejected = 0;
      const auto pool = connection_pool::create( info, { .validate = [ & ]( const connection& ) {
                                                    if( deadline == time_point::max() ) {
                                                       return true;
                                                    }
                                                    ++rejected;
                                                    std::this_thread::sleep_until( deadline );
                                                    return false;
                                                 } } );
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( pool->add_connection() );
      deadline = steady_clock::now() + 50ms;
      reject< timeout_reached >( [ & ] { return pool->connection( deadline ); } );
      deadline = time_point::max();
      const auto state = pool->statistics();
      TEST_ASSERT( ( rejected == 1 ) && ( state.idle == 1 ) && ( state.total() == 1 ) );
      TEST_ASSERT( pool->try_borrow_idle()->is_idle() );
   }

   void check_handoff( const std::string& info, const session_reset reset )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1, .reset = reset } );
      const auto pid = pool->connection()->backend_pid();
      const auto logger = std::make_shared< tao::pq::log >();
      bool borrow_logged = false;
      logger->connection_pool.reset_failed = []( const auto& ) { TEST_FAILED; };
      logger->connection_pool.borrow = [ & ]( const auto& p, const connection& c ) {
         TEST_ASSERT( c.deadline() && ( p.statistics().borrowed == 1 ) );
         borrow_logged = true;
         std::this_thread::sleep_until( *c.deadline() );
      };
      pool->set_log_handler( logger );
      reject< timeout_reached >( [ & ] { return pool->connection( steady_clock::now() + 100ms ); } );
      pool->reset_log_handler();
      const auto stats = pool->statistics();
      TEST_ASSERT( borrow_logged && ( stats.idle == 1 ) && ( stats.borrowed == 0 ) );
      const auto c = pool->connection();
      TEST_ASSERT( !c->deadline() && ( c->backend_pid() == pid ) );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_establishment( info );
      check_pool( info );
      check_addition( info );
      check_addition_completion( info );
      check_initialization( info );
      check_expiry( info );
      check_validation( info );
      check_handoff( info, session_reset::preserve );
      check_handoff( info, session_reset::discard_all );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
