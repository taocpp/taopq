// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_LIBUV_TASK_TURNS_HPP
#define TAOPQ_TEST_FRAMEWORK_LIBUV_TASK_TURNS_HPP

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "utils/macros.hpp"

#include <chrono>

#include <uv.h>

namespace
{
   void check_yields( tao::pq::connection& c, tao::pq::connection& other )
   {
      using namespace std::chrono_literals;
      int phase = 0;
      auto op = yielding_query( c, phase );
      uv_loop_t loop;
      check_uv( "uv_loop_init", uv_loop_init( &loop ) );
      request state{ op, clock_type::now() + 5s };
      check_uv( "uv_timer_init", uv_timer_init( &loop, &state.wait.timer ) );
      state.wait.timer.data = &state;
      state.advance();
      check_turns( phase, c, other, [ & ] {
         TEST_ASSERT( uv_loop_alive( &loop ) );
         // Only block once the query has a socket watch and a deadline timer.
         uv_run( &loop, state.wait.poll ? UV_RUN_ONCE : UV_RUN_NOWAIT );
         TEST_ASSERT( !state.error );
      } );
      TEST_ASSERT( state.answer == 42 );
      uv_run( &loop, UV_RUN_DEFAULT );
      check_uv( "uv_loop_close", uv_loop_close( &loop ) );
   }
}  // namespace

#endif
