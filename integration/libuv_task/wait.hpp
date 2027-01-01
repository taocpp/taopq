// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_LIBUV_TASK_WAIT_HPP
#define TAOPQ_INTEGRATION_LIBUV_TASK_WAIT_HPP

#include <format>
#include <memory>
#include <stdexcept>
#include <utility>

#include <uv.h>

#include <tao/pq/socket_interest.hpp>

namespace
{
   void check_uv( const char* operation, const int status )
   {
      if( status < 0 ) {
         throw std::runtime_error( std::format( "{}: {}", operation, uv_strerror( status ) ) );
      }
   }

   struct socket_wait
   {
      uv_timer_t timer{};
      uv_poll_t* poll = nullptr;
      uv_idle_t idle{};

      void resume_later( const uv_idle_cb callback )
      {
         // Initialize the handle on the first yield and reuse it thereafter.
         if( !idle.data ) {
            check_uv( "uv_idle_init", uv_idle_init( timer.loop, &idle ) );
            idle.data = timer.data;
         }
         check_uv( "uv_idle_start", uv_idle_start( &idle, callback ) );
      }

      void watch( const tao::pq::socket_interest interest, const uv_poll_cb callback )
      {
         auto handle = std::make_unique< uv_poll_t >();
         check_uv( "uv_poll_init_socket", uv_poll_init_socket( timer.loop, handle.get(), interest.socket ) );

         // After initialization only the close callback can free the handle.
         poll = handle.release();
         poll->data = timer.data;
         const int events = ( interest.read ? UV_READABLE : 0 ) | ( interest.write ? UV_WRITABLE : 0 );
         check_uv( "uv_poll_start", uv_poll_start( poll, events, callback ) );
      }

      void stop_watching() noexcept
      {
         // Closing the watch stops polling immediately. libpq owns the socket.
         if( auto* handle = std::exchange( poll, nullptr ) ) {
            uv_timer_stop( &timer );
            uv_close( reinterpret_cast< uv_handle_t* >( handle ), []( uv_handle_t* closed ) {
               delete reinterpret_cast< uv_poll_t* >( closed );
            } );
         }
      }

      void finish() noexcept
      {
         stop_watching();
         if( idle.data ) {
            uv_close( reinterpret_cast< uv_handle_t* >( &idle ), nullptr );
         }
         uv_close( reinterpret_cast< uv_handle_t* >( &timer ), nullptr );
      }
   };
}  // namespace

#endif
