// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_LIBUV_TASK_REQUEST_HPP
#define TAOPQ_INTEGRATION_LIBUV_TASK_REQUEST_HPP

#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <memory>
#include <stdexcept>
#include <utility>

#include <uv.h>

#include <tao/pq/task.hpp>

namespace
{
   using clock_type = std::chrono::steady_clock;

   void check_uv( const char* operation, const int status )
   {
      if( status < 0 ) {
         throw std::runtime_error( std::format( "{}: {}", operation, uv_strerror( status ) ) );
      }
   }

   auto check_deadline( const clock_type::time_point deadline ) -> clock_type::duration
   {
      const auto now = clock_type::now();
      if( now >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
      return deadline - now;
   }

   struct request
   {
      tao::pq::task< int > op;
      clock_type::time_point deadline;
      uv_timer_t timer{};
      uv_poll_t* poll = nullptr;
      uv_idle_t idle{};
      std::exception_ptr error{};
      int answer = 0;

      void start( uv_loop_t& loop ) noexcept
      {
         try {
            check_uv( "uv_timer_init", uv_timer_init( &loop, &timer ) );
            timer.data = this;
            arm_timer();
            advance();
         }
         catch( ... ) {
            fail();
         }
      }

      void arm_timer()
      {
         uv_update_time( timer.loop );
         const auto delay = std::chrono::ceil< std::chrono::milliseconds >( check_deadline( deadline ) );
         check_uv( "uv_timer_start", uv_timer_start( &timer, on_timeout, static_cast< std::uint64_t >( delay.count() ), 0 ) );
      }

      static void on_timeout( uv_timer_t* handle ) noexcept
      {
         auto& self = *static_cast< request* >( handle->data );
         try {
            // libuv's millisecond timer can fire early. Only rearm it, leaving the task suspended.
            self.arm_timer();
         }
         catch( ... ) {
            self.fail();
         }
      }

      static void on_ready( uv_poll_t* handle, const int status, int ) noexcept
      {
         static_cast< request* >( handle->data )->advance( status );
      }

      static void on_idle( uv_idle_t* handle ) noexcept
      {
         // Idle callbacks repeat. Each yield requests just one more turn.
         uv_idle_stop( handle );
         static_cast< request* >( handle->data )->advance();
      }

      void advance( const int status = 0 ) noexcept
      {
         // A poll can replace or close the socket.
         stop_watching();
         try {
            check_uv( "uv_poll callback", status );
            check_deadline( deadline );
            const auto step = op.poll( tao::pq::stop_on_yield );
            check_deadline( deadline );
            if( step.completed() ) {
               answer = step.value();
               finish();
            }
            else if( step.yielded() ) {
               resume_later();
            }
            else {
               watch();
            }
         }
         catch( ... ) {
            fail();
         }
      }

      void resume_later()
      {
         // Initialize the handle on the first yield and reuse it thereafter.
         if( !idle.data ) {
            check_uv( "uv_idle_init", uv_idle_init( timer.loop, &idle ) );
            idle.data = this;
         }
         check_uv( "uv_idle_start", uv_idle_start( &idle, on_idle ) );
      }

      void watch()
      {
         const auto interest = op.interest();
         auto handle = std::make_unique< uv_poll_t >();
         check_uv( "uv_poll_init_socket", uv_poll_init_socket( timer.loop, handle.get(), interest.socket ) );

         // After initialization only the close callback can free the handle.
         poll = handle.release();
         poll->data = this;
         const int events = ( interest.read ? UV_READABLE : 0 ) | ( interest.write ? UV_WRITABLE : 0 );
         check_uv( "uv_poll_start", uv_poll_start( poll, events, on_ready ) );
      }

      void stop_watching() noexcept
      {
         // Closing the watch stops polling immediately. libpq owns the socket.
         if( auto* handle = std::exchange( poll, nullptr ) ) {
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
         if( timer.data ) {
            uv_close( reinterpret_cast< uv_handle_t* >( &timer ), nullptr );
         }
      }

      void fail() noexcept
      {
         error = std::current_exception();
         finish();
      }
   };

   auto run( tao::pq::task< int > op, const clock_type::time_point deadline ) -> int
   {
      uv_loop_t loop;
      check_uv( "uv_loop_init", uv_loop_init( &loop ) );
      request state{ std::move( op ), deadline };
      state.start( loop );

      // Drain close callbacks before releasing the request, even on startup failure.
      uv_run( &loop, UV_RUN_DEFAULT );
      check_uv( "uv_loop_close", uv_loop_close( &loop ) );
      if( state.error ) {
         std::rethrow_exception( state.error );
      }
      return state.answer;
   }
}  // namespace

#endif
