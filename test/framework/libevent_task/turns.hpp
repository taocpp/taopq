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

#include <event2/event.h>

namespace
{
   void check_yields( tao::pq::connection& c, tao::pq::connection& other )
   {
      using namespace std::chrono_literals;
      int phase = 0;
      auto op = yielding_query( c, phase );
      const std::unique_ptr< event_base, decltype( &event_base_free ) > base( event_base_new(), event_base_free );
      TEST_ASSERT( base );
      request state{ op, clock_type::now() + 5s, base.get() };
      state.advance();
      check_turns( phase, c, other, [ & ] {
         TEST_ASSERT( event_base_loop( base.get(), EVLOOP_ONCE ) == 0 );
         TEST_ASSERT( !state.error );
      } );
      TEST_ASSERT( !state.handle && ( state.answer == 42 ) );
   }
}  // namespace

#endif
