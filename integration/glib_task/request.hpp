// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_GLIB_TASK_REQUEST_HPP
#define TAOPQ_INTEGRATION_GLIB_TASK_REQUEST_HPP

#include <chrono>
#include <exception>
#include <memory>
#include <stdexcept>
#include <utility>

#include <glib.h>

#include <tao/pq/task.hpp>

namespace
{
   // Use the source's clock and units throughout, including inside the task.
   struct clock_type
   {
      using duration = std::chrono::microseconds;
      using rep = duration::rep;
      using period = duration::period;
      using time_point = std::chrono::time_point< clock_type >;
      static constexpr bool is_steady = true;

      static auto now() noexcept -> time_point
      {
         return time_point( duration( g_get_monotonic_time() ) );
      }
   };

   void check_deadline( const clock_type::time_point deadline )
   {
      if( clock_type::now() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   struct request
   {
      tao::pq::task< int > op;
      clock_type::time_point deadline;
      gpointer tag = nullptr;
      std::exception_ptr error{};
      int answer = 0;

      auto advance( GSource* source ) noexcept -> gboolean
      {
         // The next poll can close or replace the socket.
         if( tag ) {
            g_source_remove_unix_fd( source, tag );
            tag = nullptr;
         }
         try {
            check_deadline( deadline );
            const auto step = op.poll( tao::pq::stop_on_yield );
            check_deadline( deadline );
            if( step.completed() ) {
               answer = step.value();
               return G_SOURCE_REMOVE;
            }
            if( step.yielded() ) {
               // Dispatch this source again without waiting for socket activity.
               g_source_set_ready_time( source, 0 );
               return G_SOURCE_CONTINUE;
            }

            const auto interest = op.interest();
            const int events = ( interest.read ? G_IO_IN : 0 ) | ( interest.write ? G_IO_OUT : 0 );

            tag = g_source_add_unix_fd( source, interest.socket, static_cast< GIOCondition >( events ) );
            g_source_set_ready_time( source, deadline.time_since_epoch().count() );
            return G_SOURCE_CONTINUE;
         }
         catch( ... ) {
            error = std::current_exception();
            return G_SOURCE_REMOVE;
         }
      }
   };

   auto dispatch( GSource*, GSourceFunc callback, gpointer data ) noexcept -> gboolean
   {
      return callback( data );
   }

   auto attach( request& state, GMainContext* context )
   {
      static GSourceFuncs functions{ nullptr, nullptr, dispatch, nullptr, nullptr, nullptr };
      std::unique_ptr< GSource, decltype( &g_source_unref ) > source( g_source_new( &functions, sizeof( GSource ) ), g_source_unref );
      g_source_set_callback(
         source.get(),
         []( gpointer data ) noexcept { return static_cast< request* >( data )->advance( g_main_current_source() ); },
         &state,
         nullptr );
      g_source_set_ready_time( source.get(), 0 );
      g_source_attach( source.get(), context );
      return source;
   }

   auto run( tao::pq::task< int > op, const clock_type::time_point deadline ) -> int
   {
      const std::unique_ptr< GMainContext, decltype( &g_main_context_unref ) > context( g_main_context_new(), g_main_context_unref );
      request state{ std::move( op ), deadline };
      const auto source = attach( state, context.get() );

      // The source borrows state. An iteration can wake without dispatching it.
      while( !g_source_is_destroyed( source.get() ) ) {
         g_main_context_iteration( context.get(), TRUE );
      }
      if( state.error ) {
         std::rethrow_exception( state.error );
      }
      return state.answer;
   }
}  // namespace

#endif
