// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_TASK_QUERIES_HPP
#define TAOPQ_TEST_FRAMEWORK_TASK_QUERIES_HPP

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

namespace
{
   auto divide( tao::pq::connection& c, const int divisor ) -> tao::pq::task< int >
   {
      const auto r = co_await c.execute_start( "SELECT 42 / $1::integer", divisor );
      co_return r.as< int >();
   }

   // One task can switch sockets between consecutive waits.
   auto sum( tao::pq::connection& first, tao::pq::connection& second ) -> tao::pq::task< int >
   {
      const auto a = co_await first.execute_start( "SELECT 19" );
      const auto b = co_await second.execute_start( "SELECT 23" );
      co_return a.as< int >() + b.as< int >();
   }

   auto blocked( tao::pq::connection& c ) -> tao::pq::task< int >
   {
      const auto r = co_await c.execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17425, pg_backend_pid())" );
      co_return r.as< int >();
   }
}  // namespace

#endif
