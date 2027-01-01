// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string_view>

#include <event2/event.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
   using namespace std::chrono_literals;

   // A successful query may never change descriptors or time out. Drive the
   // example's one-shot waits directly and leave the old socket readable.
   void record( evutil_socket_t, const short events, void* data ) noexcept
   {
      *static_cast< short* >( data ) = events;
   }

   void check_expired_entry( event_base* base )
   {
      socket_wait wait{ base, clock_type::time_point::min() };
      try {
         (void)wait.resume( 0 );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "operation deadline expired" );
      }
   }

   void check_readiness( event_base* base, const int socket, const int peer )
   {
      socket_wait wait{ base, clock_type::now() + 5s };
      short events = 0;
      wait.watch( { socket, false, true }, record, &events );
      TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
      TEST_ASSERT( events == EV_WRITE );
      TEST_ASSERT( event_base_loop( base, EVLOOP_NONBLOCK ) == 1 );
      TEST_ASSERT( wait.resume( events ) );

      // Only writing is possible, but both directions must be registered.
      events = 0;
      wait.watch( { socket, true, true }, record, &events );
      TEST_ASSERT( event_get_events( wait.handle.get() ) == ( EV_READ | EV_WRITE ) );
      TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
      TEST_ASSERT( events == EV_WRITE );
      TEST_ASSERT( wait.resume( events ) );

      TEST_ASSERT( write( peer, "x", 1 ) == 1 );
      for( int i = 0; i < 2; ++i ) {
         events = 0;
         wait.watch( { socket, true, false }, record, &events );
         TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
         TEST_ASSERT( events == EV_READ );
         TEST_ASSERT( wait.resume( events ) );
      }

      events = 0;
      wait.watch( { peer, true, false }, record, &events );
      TEST_ASSERT( event_base_loop( base, EVLOOP_NONBLOCK ) == 0 );
      TEST_ASSERT( events == 0 );

      // Force a timeout while the peer is still silent and the deadline is in the future.
      event_active( wait.handle.get(), EV_TIMEOUT, 0 );
      TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
      TEST_ASSERT( events == EV_TIMEOUT );
      TEST_ASSERT( !wait.resume( events ) );
      TEST_ASSERT( event_pending( wait.handle.get(), EV_TIMEOUT, nullptr ) );

      TEST_ASSERT( write( socket, "y", 1 ) == 1 );
      TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
      TEST_ASSERT( events == EV_READ );
      TEST_ASSERT( wait.resume( events ) );

      char byte;
      TEST_ASSERT( ( read( socket, &byte, 1 ) == 1 ) && ( byte == 'x' ) );
      TEST_ASSERT( ( read( peer, &byte, 1 ) == 1 ) && ( byte == 'y' ) );
   }

   void check_timeout( event_base* base, const int socket )
   {
      const auto deadline = clock_type::now() + 50ms;
      socket_wait wait{ base, deadline };
      short events = 0;
      wait.watch( { socket, false, true }, record, &events );
      TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
      TEST_ASSERT( events == EV_WRITE );
      TEST_ASSERT( wait.resume( events ) );

      // Rearm on the silent socket without starting a fresh timeout.
      wait.watch( { socket, true, false }, record, &events );
      TEST_ASSERT( wait.deadline == deadline );
      try {
         do {
            TEST_ASSERT( event_base_loop( base, EVLOOP_ONCE ) == 0 );
            TEST_ASSERT( events == EV_TIMEOUT );
         } while( !wait.resume( events ) );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "operation deadline expired" );
         TEST_ASSERT( clock_type::now() >= deadline );
      }
   }

   void check_abandonment( event_base* base, const int socket, const int peer )
   {
      short events = 0;
      {
         socket_wait wait{ base, clock_type::now() + 5s };
         wait.watch( { socket, true, false }, record, &events );
      }
      TEST_ASSERT( write( peer, "z", 1 ) == 1 );
      TEST_ASSERT( event_base_loop( base, EVLOOP_NONBLOCK ) == 1 );
      TEST_ASSERT( events == 0 );
      char byte;
      TEST_ASSERT( ( read( socket, &byte, 1 ) == 1 ) && ( byte == 'z' ) );
   }

   void run()
   {
      const std::unique_ptr< event_base, decltype( &event_base_free ) > base( event_base_new(), event_base_free );
      TEST_ASSERT( base );
      check_expired_entry( base.get() );
      int sockets[ 2 ];
      TEST_ASSERT( socketpair( AF_UNIX, SOCK_STREAM, 0, sockets ) == 0 );
      const auto [ socket, peer ] = sockets;
      check_readiness( base.get(), socket, peer );
      check_timeout( base.get(), socket );
      check_abandonment( base.get(), socket, peer );
      TEST_ASSERT( close( peer ) == 0 );
      TEST_ASSERT( close( socket ) == 0 );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
