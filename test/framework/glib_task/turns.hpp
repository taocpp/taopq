// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_GLIB_TASK_TURNS_HPP
#define TAOPQ_TEST_FRAMEWORK_GLIB_TASK_TURNS_HPP

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "utils/macros.hpp"

#include <chrono>
#include <memory>

#include <glib.h>

namespace
{
   void check_yields( tao::pq::connection& c, tao::pq::connection& other )
   {
      using namespace std::chrono_literals;
      int phase = 0;
      auto op = yielding_query( c, phase );
      const std::unique_ptr< GMainContext, decltype( &g_main_context_unref ) > context( g_main_context_new(), g_main_context_unref );
      request state{ op, clock_type::now() + 5s };
      const auto source = attach( state, context.get() );
      const auto dispatch_once = [ & ] {
         TEST_ASSERT( !g_source_is_destroyed( source.get() ) );
         while( !g_main_context_iteration( context.get(), TRUE ) ) {
            // A wakeup need not dispatch a source.
         }
         TEST_ASSERT( !state.error );
      };
      dispatch_once();
      check_turns( phase, c, other, dispatch_once );
      TEST_ASSERT( g_source_is_destroyed( source.get() ) && ( state.answer == 42 ) );
   }
}  // namespace

#endif
