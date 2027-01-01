// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_LIBUV_TASK_TURNS_HPP
#define TAOPQ_TEST_FRAMEWORK_LIBUV_TASK_TURNS_HPP

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string_view>

#include <uv.h>

#include <tao/pq/log.hpp>

namespace
{
   using namespace std::chrono_literals;

   auto active( const auto& handle ) -> bool
   {
      return uv_is_active( reinterpret_cast< const uv_handle_t* >( &handle ) ) != 0;
   }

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

   void fire_early( request& state )
   {
      // Simulate a one-shot timer firing without dispatching socket or idle events.
      TEST_ASSERT( active( state.timer ) );
      TEST_ASSERT( uv_timer_stop( &state.timer ) == 0 );
      const auto deadline = state.deadline;
      const auto before = clock_type::now();
      request::on_timeout( &state.timer );
      const auto after = clock_type::now();
      TEST_ASSERT( !state.error && active( state.timer ) );

      // libuv still reports the full delay because its cached time hasn't advanced.
      const auto delay = std::chrono::milliseconds( uv_timer_get_due_in( &state.timer ) );
      TEST_ASSERT( delay >= ( deadline - after ) );
      TEST_ASSERT( delay <= std::chrono::ceil< std::chrono::milliseconds >( deadline - before ) );
   }

   void check_early_timeout( uv_loop_t& loop, tao::pq::connection& c, tao::pq::connection& other )
   {
      const auto blocker = hold_query( c, other );
      request state{ blocked( c ), clock_type::now() + 5s };
      state.start( loop );
      auto* const watch = state.poll;
      TEST_ASSERT( !state.error && watch && active( *watch ) );

      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.consume_input.before = []( const auto& ) { TEST_FAILED; };
      c.set_log_handler( logger );
      fire_early( state );
      c.reset_log_handler();
      TEST_ASSERT( ( state.poll == watch ) && active( *watch ) );

      blocker->rollback();
      TEST_ASSERT( uv_run( &loop, UV_RUN_DEFAULT ) == 0 );
      TEST_ASSERT( !state.error && ( state.answer == 42 ) && c.is_idle() );
   }

   void check_abandonment( uv_loop_t& loop, tao::pq::connection& other )
   {
      const auto c = tao::pq::connection::create( tao::pq::internal::test_database() );
      int phase = 0;
      {
         request state{ yielding_query( *c, phase ), clock_type::now() + 5s };
         state.start( loop );
         TEST_ASSERT( ( phase == 1 ) && active( state.idle ) );
         state.finish();
         TEST_ASSERT( uv_run( &loop, UV_RUN_DEFAULT ) == 0 );
      }
      TEST_ASSERT( ( phase == 1 ) && c->is_idle() );

      const auto blocker = hold_query( *c, other );
      {
         request state{ blocked( *c ), clock_type::now() + 5s };
         state.start( loop );
         TEST_ASSERT( state.poll && !c->is_idle() );
         state.finish();
         TEST_ASSERT( uv_run( &loop, UV_RUN_DEFAULT ) == 0 );
         TEST_ASSERT( c->is_open() );
      }
      TEST_ASSERT( !c->is_open() );
      blocker->rollback();
   }

   void check_yields( tao::pq::connection& c, tao::pq::connection& other )
   {
      check_expired_entry( c );
      uv_loop_t loop;
      check_uv( "uv_loop_init", uv_loop_init( &loop ) );
      check_early_timeout( loop, c, other );
      check_abandonment( loop, other );

      int phase = 0;
      request state{ yielding_query( c, phase ), clock_type::now() + 5s };
      state.start( loop );
      fire_early( state );
      check_turns( phase, c, other, [ & ] {
         TEST_ASSERT( active( state.timer ) );
         if( phase == 3 ) {
            TEST_ASSERT( state.poll && active( *state.poll ) && !active( state.idle ) );
            uv_run( &loop, UV_RUN_ONCE );
         }
         else {
            TEST_ASSERT( !state.poll && active( state.idle ) );
            // Return after the yield even if the callback starts a blocked query.
            uv_run( &loop, UV_RUN_NOWAIT );
         }
         TEST_ASSERT( !state.error );
      } );
      TEST_ASSERT( state.answer == 42 );
      TEST_ASSERT( uv_run( &loop, UV_RUN_DEFAULT ) == 0 );
      check_uv( "uv_loop_close", uv_loop_close( &loop ) );
   }
}  // namespace

#endif
