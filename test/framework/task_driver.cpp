// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "turns.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <stdexcept>
#include <string_view>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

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

   void check_tasks()
   {
      const auto info = tao::pq::internal::test_database();
      const auto c = tao::pq::connection::create( info );
      const auto other = tao::pq::connection::create( info );
      check_expired_entry( *c );
      check_yields( *c, *other );
      try {
         (void)run( after_yield( divide( *c, 0 ) ), clock_type::now() + 5s );
         TEST_FAILED;
      }
      catch( const tao::pq::division_by_zero& e ) {
         TEST_ASSERT( e.sqlstate == "22012" );
      }
      TEST_ASSERT( run( sum( *c, *other ), clock_type::now() + 5s ) == 42 );

      // Let the driver start the query after the yield and time out while waiting.
      const auto blocker = hold_query( *c, *other );
      const auto deadline = clock_type::now() + 100ms;
      try {
         (void)run( after_yield( blocked( *c ) ), deadline );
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
