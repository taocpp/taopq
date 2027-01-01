// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "request.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

namespace
{
   using namespace std::chrono_literals;

   auto divide( tao::pq::connection& c, const int divisor ) -> tao::pq::task< int >
   {
      const auto r = co_await c.execute_start( "SELECT 42 / $1::integer", divisor );
      co_return r.as< int >();
   }

   auto blocked( tao::pq::connection& c ) -> tao::pq::task< int >
   {
      const auto r = co_await c.execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17425, pg_backend_pid())" );
      co_return r.as< int >();
   }

   void check_tasks()
   {
      const auto info = tao::pq::internal::test_database();
      const auto c = tao::pq::connection::create( info );
      try {
         (void)run( divide( *c, 0 ), clock_type::now() + 5s );
         TEST_FAILED;
      }
      catch( const tao::pq::division_by_zero& e ) {
         TEST_ASSERT( e.sqlstate == "22012" );
      }
      TEST_ASSERT( run( divide( *c, 1 ), clock_type::now() + 5s ) == 42 );

      // Keep the response pending until the driver abandons the task.
      const auto other = tao::pq::connection::create( info );
      const auto blocker = other->transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17425, $1::integer)", c->backend_pid() );
      auto op = blocked( *c );
      TEST_ASSERT( !op.poll() );
      const auto deadline = clock_type::now() + 100ms;
      try {
         (void)run( std::move( op ), deadline );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "operation deadline expired" );
         TEST_ASSERT( clock_type::now() >= deadline );
      }
      TEST_ASSERT( !c->is_open() );
      blocker->rollback();
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( check_tasks );
}
