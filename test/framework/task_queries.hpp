// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_TASK_QUERIES_HPP
#define TAOPQ_TEST_FRAMEWORK_TASK_QUERIES_HPP

#include "utils/macros.hpp"

#include <utility>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

namespace
{
   auto divide( tao::pq::connection& c, const int divisor ) -> tao::pq::task< int >
   {
      const auto r = co_await c.execute_start( "SELECT 42 / $1::integer", divisor );
      co_return r.as< int >();
   }

   auto after_yield( tao::pq::task< int > child ) -> tao::pq::task< int >
   {
      co_await tao::pq::yield();
      co_return co_await std::move( child );
   }

   // One task can switch sockets between consecutive waits.
   auto sum( tao::pq::connection& first, tao::pq::connection& second ) -> tao::pq::task< int >
   {
      const auto a = co_await first.execute_start( "SELECT 19" );
      const auto b = co_await second.execute_start( "SELECT 23" );
      co_return a.as< int >() + b.as< int >();
   }

   auto hold_query( tao::pq::connection& c, tao::pq::connection& other )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17425, $1::integer)", c.backend_pid() );
      return blocker;
   }

   auto blocked( tao::pq::connection& c ) -> tao::pq::task< int >
   {
      const auto r = co_await c.execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17425, pg_backend_pid())" );
      co_return r.as< int >();
   }

   auto yielding_query( tao::pq::connection& c, int& phase ) -> tao::pq::task< int >
   {
      phase = 1;
      co_await tao::pq::yield();
      phase = 2;
      co_await tao::pq::yield();
      phase = 3;
      const auto answer = co_await blocked( c );
      phase = 4;
      co_await tao::pq::yield();
      phase = 5;
      co_return answer;
   }

   // Inspect the task between dispatches. An inline poll would run straight
   // through both yields and still produce the right final answer.
   void check_turns( const int& phase, tao::pq::connection& c, tao::pq::connection& other, const auto& dispatch_once )
   {
      TEST_ASSERT( phase == 1 );
      dispatch_once();
      TEST_ASSERT( phase == 2 );

      const auto blocker = hold_query( c, other );
      dispatch_once();
      TEST_ASSERT( ( phase == 3 ) && !c.is_idle() );
      blocker->rollback();
      while( phase == 3 ) {
         dispatch_once();
      }
      TEST_ASSERT( ( phase == 4 ) && c.is_idle() );
      dispatch_once();
      TEST_ASSERT( phase == 5 );
   }
}  // namespace

#endif
