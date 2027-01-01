// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_GLIB_TASK_TURNS_HPP
#define TAOPQ_TEST_FRAMEWORK_GLIB_TASK_TURNS_HPP

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <glib.h>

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

   void dispatch_once( GMainContext* context, GSource* source, const request& state )
   {
      TEST_ASSERT( !g_source_is_destroyed( source ) );
      while( !g_main_context_iteration( context, TRUE ) ) {
         // A wakeup need not dispatch a source.
      }
      if( state.error ) {
         std::rethrow_exception( state.error );
      }
   }

   void check_abandonment( GMainContext* context, tao::pq::connection& c, tao::pq::connection& other )
   {
      int phase = 0;
      {
         request state{ yielding_query( c, phase ), clock_type::now() + 5s };
         const auto source = attach( state, context );
         dispatch_once( context, source.get(), state );
         TEST_ASSERT( phase == 1 );
         g_source_destroy( source.get() );
      }
      TEST_ASSERT( !g_main_context_iteration( context, FALSE ) );
      TEST_ASSERT( ( phase == 1 ) && c.is_idle() );

      const auto blocker = hold_query( c, other );
      {
         request state{ blocked( c ), clock_type::now() + 5s };
         const auto source = attach( state, context );
         dispatch_once( context, source.get(), state );
         TEST_ASSERT( !c.is_idle() );
         g_source_destroy( source.get() );
         TEST_ASSERT( c.is_open() );
      }
      TEST_ASSERT( !c.is_open() );
      blocker->rollback();
      TEST_ASSERT( !g_main_context_iteration( context, FALSE ) );
   }

   auto two_queries( tao::pq::connection& first, tao::pq::connection& second ) -> tao::pq::task< int >
   {
      const auto a = co_await blocked( first );
      const auto b = co_await blocked( second );
      co_return a + b;
   }

   auto poll_descriptors( GMainContext* context ) -> std::vector< GPollFD >
   {
      TEST_ASSERT( g_main_context_acquire( context ) );
      const std::unique_ptr< GMainContext, decltype( &g_main_context_release ) > acquired( context, g_main_context_release );
      gint priority;
      (void)g_main_context_prepare( context, &priority );

      // The private context's registrations stay fixed between the two queries.
      gint timeout;
      const auto count = g_main_context_query( context, priority, &timeout, nullptr, 0 );
      std::vector< GPollFD > fds( static_cast< std::size_t >( count ) );
      TEST_ASSERT( g_main_context_query( context, priority, &timeout, fds.data(), count ) == count );
      return fds;
   }

   void check_socket_switch( GMainContext* context, tao::pq::connection& first, tao::pq::connection& second, tao::pq::connection& other )
   {
      // Releasing the first lock lets the same poll switch to the second socket.
      const auto block_second = hold_query( second, other );
      const auto block_first = hold_query( first, second );

      const auto deadline = clock_type::now() + 5s;
      request state{ two_queries( first, second ), deadline };
      const auto source = attach( state, context );
      const auto check_wait = [ & ]( const tao::pq::connection& active, const tao::pq::connection& inactive ) {
         TEST_ASSERT( !active.is_idle() );
         TEST_ASSERT( g_source_get_ready_time( source.get() ) == deadline.time_since_epoch().count() );

         // The lock delays the result, but server messages can make the socket readable.
         const auto interest = state.op.interest();
         TEST_ASSERT( interest.socket == active.socket() );
         const auto fds = poll_descriptors( context );
         const auto watch = std::ranges::find( fds, interest.socket, &GPollFD::fd );
         TEST_ASSERT( watch != fds.end() );
         TEST_ASSERT( ( ( watch->events & G_IO_IN ) != 0 ) == interest.read );
         TEST_ASSERT( ( ( watch->events & G_IO_OUT ) != 0 ) == interest.write );
         TEST_ASSERT( std::ranges::find( fds, inactive.socket(), &GPollFD::fd ) == fds.end() );
      };
      dispatch_once( context, source.get(), state );
      check_wait( first, second );
      block_first->rollback();
      while( !first.is_idle() ) {
         dispatch_once( context, source.get(), state );
      }
      check_wait( second, first );
      block_second->rollback();
      while( !g_source_is_destroyed( source.get() ) ) {
         dispatch_once( context, source.get(), state );
      }
      TEST_ASSERT( ( state.answer == 84 ) && second.is_idle() );
   }

   void check_yields( tao::pq::connection& c, tao::pq::connection& other )
   {
      check_expired_entry( c );

      int phase = 0;
      const std::unique_ptr< GMainContext, decltype( &g_main_context_unref ) > context( g_main_context_new(), g_main_context_unref );
      request state{ yielding_query( c, phase ), clock_type::now() + 5s };
      const auto source = attach( state, context.get() );
      const auto next = [ & ] {
         dispatch_once( context.get(), source.get(), state );
         if( phase == 4 ) {
            // The query has finished, but the source is still attached for the final yield.
            const auto fds = poll_descriptors( context.get() );
            TEST_ASSERT( std::ranges::find( fds, c.socket(), &GPollFD::fd ) == fds.end() );
         }
      };
      next();
      check_turns( phase, c, other, next );
      TEST_ASSERT( g_source_is_destroyed( source.get() ) && ( state.answer == 42 ) );

      const auto extra = tao::pq::connection::create( tao::pq::internal::test_database() );
      check_socket_switch( context.get(), c, *extra, other );
      check_abandonment( context.get(), *extra, other );
   }
}  // namespace

#endif
