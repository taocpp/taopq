// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXPERIMENTAL_GLIB_HPP
#define TAO_PQ_EXPERIMENTAL_GLIB_HPP

#include <algorithm>
#include <chrono>

#include <glib.h>

#include <tao/pq/experimental/task_group.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq::internal
{
   class glib_registration
   {
      group_request& m_receiver;
      GSource* m_source;
      gpointer m_tag = nullptr;

      static auto dispatch( GSource*, GSourceFunc callback, gpointer data ) noexcept -> gboolean
      {
         return callback( data );
      }

      static auto notify( gpointer data ) noexcept -> gboolean
      {
         auto& self = *static_cast< glib_registration* >( data );
         if( self.m_tag && !g_source_query_unix_fd( self.m_source, self.m_tag ) ) {
            self.m_receiver.timeout();
         }
         else {
            self.m_receiver.ready();
         }
         // The receiver may already have destroyed the source.
         return G_SOURCE_CONTINUE;
      }

   public:
      using context_type = GMainContext*;

      glib_registration( context_type context, group_request& receiver )
         : m_receiver( receiver )
      {
         static GSourceFuncs functions{ nullptr, nullptr, dispatch, nullptr, nullptr, nullptr };
         m_source = g_source_new( &functions, sizeof( GSource ) );
         g_source_set_callback( m_source, notify, this, nullptr );
         g_source_attach( m_source, context );
      }

      glib_registration( const glib_registration& ) = delete;
      void operator=( const glib_registration& ) = delete;

      ~glib_registration()
      {
         g_source_destroy( m_source );
         g_source_unref( m_source );
      }

      void schedule() noexcept
      {
         g_source_set_ready_time( m_source, 0 );
      }

      void watch( const socket_interest interest, const group_deadline deadline ) noexcept
      {
         const int events = ( interest.read ? G_IO_IN : 0 ) | ( interest.write ? G_IO_OUT : 0 );
         m_tag = g_source_add_unix_fd( m_source, interest.socket, static_cast< GIOCondition >( events ) );
         if( deadline ) {
            // steady_clock and GLib need not have the same epoch.
            using namespace std::chrono;
            const auto delay = std::max( 0us, ceil< microseconds >( *deadline - group_clock::now() ) );
            g_source_set_ready_time( m_source, g_get_monotonic_time() + delay.count() );
         }
      }

      void stop() noexcept
      {
         if( m_tag ) {
            g_source_remove_unix_fd( m_source, m_tag );
            m_tag = nullptr;
         }
         g_source_set_ready_time( m_source, -1 );
      }
   };

}  // namespace tao::pq::internal

namespace tao::pq::glib
{
   using task_group = internal::basic_task_group< internal::glib_registration >;

}  // namespace tao::pq::glib

#endif
