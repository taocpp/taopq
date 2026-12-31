// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_GLIB_WAIT_HPP
#define TAOPQ_INTEGRATION_GLIB_WAIT_HPP

#include <stdexcept>

#include <glib.h>

#include <tao/pq/socket_interest.hpp>

namespace
{
   auto dispatch( GSource*, GSourceFunc callback, gpointer data ) noexcept -> gboolean
   {
      return callback( data );
   }

   auto make_source( GSourceFunc callback, gpointer data, GDestroyNotify destroy ) noexcept -> GSource*
   {
      // Only dispatch is needed. GLib checks the descriptor and ready time,
      // and the destroy notifier releases the callback data.
      static GSourceFuncs functions{ nullptr, nullptr, dispatch, nullptr, nullptr, nullptr };
      auto* source = g_source_new( &functions, sizeof( GSource ) );
      g_source_set_callback( source, callback, data, destroy );
      g_source_set_ready_time( source, 0 );  // Poll once before waiting for I/O.
      return source;
   }

   struct socket_wait
   {
      gint64 deadline;
      gpointer tag = nullptr;

      void check_deadline() const
      {
         if( g_get_monotonic_time() >= deadline ) {
            throw std::runtime_error( "operation deadline expired" );
         }
      }

      void resume()
      {
         // Polling can replace or close the socket. Remove even an unchanged watch.
         if( tag ) {
            g_source_remove_unix_fd( g_main_current_source(), tag );
            tag = nullptr;
         }
         check_deadline();
      }

      auto watch( const tao::pq::socket_interest interest ) -> gboolean
      {
         auto* source = g_main_current_source();
         const int events = ( interest.read ? G_IO_IN : 0 ) | ( interest.write ? G_IO_OUT : 0 );
         tag = g_source_add_unix_fd( source, interest.socket, static_cast< GIOCondition >( events ) );
         g_source_set_ready_time( source, deadline );
         return G_SOURCE_CONTINUE;
      }
   };
}  // namespace

#endif
