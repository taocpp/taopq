// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../../example/multiplexed/poll.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <stdexcept>

namespace
{
   using namespace multiplexed;

   void run()
   {
      operation a{ 20 };
      operation b{ 10 };
      a.wait( { 7, true, false } );
      const auto capture = [ & ] { return registrations< 2 >( { &a, &b } ); };
      const auto check = [ & ]( const int socket, const short events ) {
         const auto watches = capture();
         TEST_ASSERT( ( watches.count == 1 ) && watches.runnable && ( watches.deadline == 10 ) );
         TEST_ASSERT( ( watches.owners[ 0 ] == &a ) && ( watches.sockets[ 0 ].events == events ) );
         TEST_ASSERT( static_cast< int >( watches.sockets[ 0 ].fd ) == socket );
      };
      check( 7, POLLIN );
      a.wait( { 7, false, true } );
      check( 7, POLLOUT );
      a.wait( { 7, true, false } );
      check( 7, POLLIN );
      a.wait( { 7, true, true } );
      check( 7, POLLIN | POLLOUT );
      a.wait( { 9, true, false } );
      check( 9, POLLIN );

      auto first = capture();
      first.sockets[ 0 ].revents = POLLIN;
      first.deliver();
      TEST_ASSERT( a.ready() && a.notified && ( capture().count == 0 ) );
      a.wait( { 9, false, true } );
      a.finish();
      TEST_ASSERT( !a.ready() && ( capture().count == 0 ) );

      // Reusing a descriptor starts with no events and a new owner.
      b.wait( { 9, true, false } );
      auto second = capture();
      TEST_ASSERT( ( second.count == 1 ) && !second.runnable && ( second.owners[ 0 ] == &b ) );
      second.deliver();
      TEST_ASSERT( !b.ready() && !b.notified );
      second.sockets[ 0 ].revents = POLLHUP;
      second.deliver();
      TEST_ASSERT( b.ready() && b.notified && !a.ready() );
      b.finish();
      TEST_ASSERT( !next_turn( { &a, &b } ) );

      // A local continuation cannot hide an expired peer, even with no wait.
      operation busy{ PQgetCurrentTimeUSec() + 10'000'000 };
      operation timer{ busy.deadline };
      TEST_ASSERT( next_turn( { &busy, &timer } ) );
      timer.deadline = 0;
      try {
         (void)next_turn( { &busy, &timer } );
         TEST_FAILED;
      }
      catch( const std::runtime_error& ) {
         TEST_ASSERT( busy.ready() );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
