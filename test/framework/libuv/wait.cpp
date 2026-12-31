// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <stdexcept>
#include <string_view>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
   // A successful query may never rearm a watch on the same socket or
   // time out. Exercise both paths and check that every handle closes.
   enum class scenario
   {
      readiness,
      timeout
   };

   // After the first write-ready callback, rearm on the same unread byte.
   constexpr int read_waits = 3;

   struct probe
   {
      socket_wait wait;
      int socket;
      int peer;
      int callbacks = 0;
      bool expired = false;

      static void on_ready( uv_poll_t* handle, const int status, const int events ) noexcept
      {
         auto& self = *static_cast< probe* >( handle->data );
         TEST_ASSERT( status == 0 );
         self.wait.stop_watching();

         ++self.callbacks;
         if( self.callbacks == 1 ) {
            // Only writing is possible on the initial combined watch.
            TEST_ASSERT( ( events & UV_WRITABLE ) != 0 );
            TEST_ASSERT( write( self.peer, "x", 1 ) == 1 );
         }
         else {
            TEST_ASSERT( ( events & UV_READABLE ) != 0 );
            if( self.callbacks == ( 1 + read_waits ) ) {
               self.wait.finish();
               return;
            }
         }

         // Reuse the socket while the old handle still awaits its close callback.
         try {
            self.wait.watch( { self.socket, true, false }, on_ready );
         }
         catch( ... ) {
            TEST_FAILED;
         }
      }

      static void on_timeout( uv_timer_t* timer ) noexcept
      {
         auto& self = *static_cast< probe* >( timer->data );
         try {
            self.wait.check_deadline();
            TEST_FAILED;
         }
         catch( const std::runtime_error& e ) {
            TEST_ASSERT( std::string_view( e.what() ) == "operation deadline expired" );
         }
         self.expired = true;
         self.wait.finish();
      }
   };

   void check_wait( const scenario test )
   {
      const bool timeout = ( test == scenario::timeout );
      int sockets[ 2 ];
      TEST_ASSERT( socketpair( AF_UNIX, SOCK_STREAM, 0, sockets ) == 0 );
      const auto [ socket, peer ] = sockets;
      uv_loop_t loop;
      check_uv( "uv_loop_init", uv_loop_init( &loop ) );
      probe op{ {}, socket, peer };
      check_uv( "uv_timer_init", uv_timer_init( &loop, &op.wait.timer ) );
      op.wait.timer.data = &op;
      check_uv( "uv_timer_start", uv_timer_start( &op.wait.timer, probe::on_timeout, timeout ? 20 : 5000, 0 ) );

      op.wait.watch( { socket, true, !timeout }, probe::on_ready );
      TEST_ASSERT( uv_run( &loop, UV_RUN_DEFAULT ) == 0 );
      check_uv( "uv_loop_close", uv_loop_close( &loop ) );
      TEST_ASSERT( op.expired == timeout );
      TEST_ASSERT( op.callbacks == ( timeout ? 0 : ( 1 + read_waits ) ) );

      // After either exit the borrowed socket must still work.
      TEST_ASSERT( fcntl( socket, F_GETFD ) != -1 );
      if( timeout ) {
         TEST_ASSERT( write( peer, "x", 1 ) == 1 );
      }
      char byte;
      TEST_ASSERT( ( read( socket, &byte, 1 ) == 1 ) && ( byte == 'x' ) );
      TEST_ASSERT( close( peer ) == 0 );
      TEST_ASSERT( close( socket ) == 0 );
   }

   void run()
   {
      check_wait( scenario::readiness );
      check_wait( scenario::timeout );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
