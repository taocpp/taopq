// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_LIBUV_TASK_REQUEST_HPP
#define TAOPQ_INTEGRATION_LIBUV_TASK_REQUEST_HPP

#include "wait.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <stdexcept>

#include <uv.h>

#include <tao/pq/task.hpp>

namespace
{
   using clock_type = std::chrono::steady_clock;

   void check_deadline( const clock_type::time_point deadline )
   {
      if( clock_type::now() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   struct request
   {
      tao::pq::task< int >& op;
      clock_type::time_point deadline;
      socket_wait wait{};
      std::exception_ptr error{};
      int answer = 0;

      static void on_ready( uv_poll_t* handle, const int status, int ) noexcept
      {
         static_cast< request* >( handle->data )->advance( status );
      }

      static void on_timeout( uv_timer_t* handle ) noexcept
      {
         static_cast< request* >( handle->data )->advance();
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
         wait.stop_watching();
         try {
            check_uv( "uv_poll callback", status );
            check_deadline( deadline );
            const auto step = op.poll( tao::pq::stop_on_yield );
            check_deadline( deadline );
            if( step.completed() ) {
               answer = step.value();
               wait.finish();
               return;
            }
            if( step.yielded() ) {
               wait.resume_later( on_idle );
               return;
            }

            wait.watch( op.interest(), on_ready );
            // Refresh libuv's cached time and round up to whole milliseconds.
            uv_update_time( wait.timer.loop );
            const auto remaining = std::chrono::ceil< std::chrono::milliseconds >( deadline - clock_type::now() );
            const auto delay = ( remaining.count() > 0 ) ? static_cast< std::uint64_t >( remaining.count() ) : 0;
            check_uv( "uv_timer_start", uv_timer_start( &wait.timer, on_timeout, delay, 0 ) );
         }
         catch( ... ) {
            // Rethrow only after libuv has drained the close callbacks.
            error = std::current_exception();
            wait.finish();
         }
      }
   };

   auto run( tao::pq::task< int > op, const clock_type::time_point deadline ) -> int
   {
      uv_loop_t loop;
      check_uv( "uv_loop_init", uv_loop_init( &loop ) );
      request state{ op, deadline };
      const int status = uv_timer_init( &loop, &state.wait.timer );
      if( status < 0 ) {
         uv_loop_close( &loop );
         check_uv( "uv_timer_init", status );
      }

      state.wait.timer.data = &state;
      state.advance();
      uv_run( &loop, UV_RUN_DEFAULT );
      check_uv( "uv_loop_close", uv_loop_close( &loop ) );
      if( state.error ) {
         std::rethrow_exception( state.error );
      }
      return state.answer;
   }
}  // namespace

#endif
