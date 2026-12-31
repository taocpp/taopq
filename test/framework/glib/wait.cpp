// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <optional>
#include <stdexcept>
#include <string_view>

#include <glib.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
   // Drive the example's source on a private context. A successful query
   // cannot guarantee that the descriptor changes or the deadline fires.
   struct probe
   {
      std::optional< tao::pq::socket_interest > next;
      gint64 timeout = 5 * G_TIME_SPAN_SECOND;
      socket_wait wait{};
      int calls = 0;
      bool expired = false;
      bool destroyed = false;

      static auto advance( gpointer data ) noexcept -> gboolean
      {
         auto& self = *static_cast< probe* >( data );
         ++self.calls;
         if( self.calls == 1 ) {
            self.wait.deadline = g_get_monotonic_time() + self.timeout;
         }
         try {
            self.wait.resume();
            if( self.next ) {
               return self.wait.watch( *self.next );
            }
         }
         catch( const std::runtime_error& e ) {
            TEST_ASSERT( std::string_view( e.what() ) == "operation deadline expired" );
            TEST_ASSERT( g_get_monotonic_time() >= self.wait.deadline );
            self.expired = true;
         }
         return G_SOURCE_REMOVE;
      }

      auto attach( GMainContext* context ) -> GSource*
      {
         auto* source = make_source( advance, this, []( gpointer data ) { static_cast< probe* >( data )->destroyed = true; } );
         g_source_attach( source, context );
         return source;
      }
   };

   void check_readiness( GMainContext* context, const int socket, const int peer )
   {
      probe op{ tao::pq::socket_interest{ socket, true, true } };
      auto* source = op.attach( context );
      TEST_ASSERT( g_main_context_iteration( context, FALSE ) );  // Initial dispatch.

      // Only writing is possible. Rearm for reading alone and leave a byte unread.
      op.next = { socket, true, false };
      TEST_ASSERT( g_main_context_iteration( context, FALSE ) );
      TEST_ASSERT( !g_main_context_iteration( context, FALSE ) );
      TEST_ASSERT( write( peer, "x", 1 ) == 1 );
      TEST_ASSERT( g_main_context_iteration( context, FALSE ) );

      // Repeated readiness on the old socket must stop after replacement.
      op.next = { peer, true, false };
      TEST_ASSERT( g_main_context_iteration( context, FALSE ) );
      TEST_ASSERT( !g_main_context_iteration( context, FALSE ) );
      op.next.reset();
      TEST_ASSERT( write( socket, "y", 1 ) == 1 );
      TEST_ASSERT( g_main_context_iteration( context, FALSE ) );
      TEST_ASSERT( ( op.calls == 5 ) && !op.expired && op.destroyed );
      TEST_ASSERT( g_source_is_destroyed( source ) );
      g_source_unref( source );

      char byte;
      TEST_ASSERT( ( read( socket, &byte, 1 ) == 1 ) && ( byte == 'x' ) );
      TEST_ASSERT( ( read( peer, &byte, 1 ) == 1 ) && ( byte == 'y' ) );
   }

   void check_timeout( GMainContext* context, const int socket )
   {
      probe op{ tao::pq::socket_interest{ socket, true, false }, 20 * G_TIME_SPAN_MILLISECOND };
      auto* source = op.attach( context );
      TEST_ASSERT( g_main_context_iteration( context, FALSE ) );
      TEST_ASSERT( !op.expired );
      // Updating a source can wake the context without dispatching it.
      while( !op.destroyed ) {
         (void)g_main_context_iteration( context, TRUE );
      }
      TEST_ASSERT( ( op.calls == 2 ) && op.expired && op.destroyed );
      g_source_unref( source );
   }

   void check_abandonment( GMainContext* context, const int socket, const int peer )
   {
      probe op{ tao::pq::socket_interest{ socket, true, false } };
      auto* source = op.attach( context );
      TEST_ASSERT( g_main_context_iteration( context, FALSE ) );
      g_source_destroy( source );
      g_source_unref( source );
      TEST_ASSERT( op.destroyed );

      TEST_ASSERT( write( peer, "z", 1 ) == 1 );
      TEST_ASSERT( !g_main_context_iteration( context, FALSE ) );
      TEST_ASSERT( op.calls == 1 );
      char byte;
      TEST_ASSERT( ( read( socket, &byte, 1 ) == 1 ) && ( byte == 'z' ) );
   }

   void run()
   {
      int sockets[ 2 ];
      TEST_ASSERT( socketpair( AF_UNIX, SOCK_STREAM, 0, sockets ) == 0 );
      const auto [ socket, peer ] = sockets;
      auto* context = g_main_context_new();
      check_readiness( context, socket, peer );
      check_timeout( context, socket );
      check_abandonment( context, socket, peer );
      g_main_context_unref( context );
      TEST_ASSERT( close( peer ) == 0 );
      TEST_ASSERT( close( socket ) == 0 );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
