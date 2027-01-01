// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_LIBEVENT_TASK_TURNS_HPP
#define TAOPQ_TEST_FRAMEWORK_LIBEVENT_TASK_TURNS_HPP

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "utils/macros.hpp"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string_view>

#include <event2/event.h>

#include <tao/pq/log.hpp>

namespace
{
   using namespace std::chrono_literals;

   void check_expired_entry( tao::pq::connection& c )
   {
      int phase = 0;
      try {
         (void)run( yielding_query( c, phase ), clock_type::time_point::min() );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "operation deadline expired" );
         TEST_ASSERT( phase == 0 );
      }
   }

   void check_early_timeout( event_base* base, tao::pq::connection& c, tao::pq::connection& other )
   {
      const auto blocker = hold_query( c, other );
      request state{ blocked( c ), clock_type::now() + 5s, base };
      state.advance();
      const auto check_wait = [ & ] {
         TEST_ASSERT( !state.error && state.handle );
         const auto interest = state.op.interest();
         TEST_ASSERT( event_get_fd( state.handle.get() ) == interest.socket );
         const auto events = event_pending( state.handle.get(), EV_READ | EV_WRITE | EV_TIMEOUT, nullptr );
         TEST_ASSERT( ( ( events & EV_READ ) != 0 ) == interest.read );
         TEST_ASSERT( ( ( events & EV_WRITE ) != 0 ) == interest.write );
         TEST_ASSERT( ( events & EV_TIMEOUT ) != 0 );
      };
      check_wait();

      // Remove the socket first so server messages cannot add EV_READ to the timeout.
      TEST_ASSERT( event_del( state.handle.get() ) == 0 );
      event_active( state.handle.get(), EV_TIMEOUT, 0 );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.consume_input.before = []( const auto& ) { TEST_FAILED; };
      c.set_log_handler( logger );
      TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
      c.reset_log_handler();
      check_wait();

      blocker->rollback();
      TEST_ASSERT( event_base_dispatch( base ) >= 0 );
      TEST_ASSERT( !state.error && !state.handle && ( state.answer == 42 ) && c.is_idle() );
   }

   void check_yields( tao::pq::connection& c, tao::pq::connection& other )
   {
      check_expired_entry( c );
      const std::unique_ptr< event_base, decltype( &event_base_free ) > base( event_base_new(), event_base_free );
      TEST_ASSERT( base );
      check_early_timeout( base.get(), c, other );

      int phase = 0;
      request state{ yielding_query( c, phase ), clock_type::now() + 5s, base.get() };
      state.advance();
      check_turns( phase, c, other, [ & ] {
         TEST_ASSERT( event_base_loop( base.get(), EVLOOP_ONCE ) == 0 );
         TEST_ASSERT( !state.error );
      } );
      TEST_ASSERT( !state.handle && ( state.answer == 42 ) );
   }
}  // namespace

#endif
