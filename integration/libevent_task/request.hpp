// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_LIBEVENT_TASK_REQUEST_HPP
#define TAOPQ_INTEGRATION_LIBEVENT_TASK_REQUEST_HPP

#include <chrono>
#include <exception>
#include <memory>
#include <stdexcept>

#include <event2/event.h>

#include <tao/pq/task.hpp>

namespace
{
   using clock_type = std::chrono::steady_clock;

   auto check_deadline( const clock_type::time_point deadline ) -> clock_type::duration
   {
      const auto remaining = deadline - clock_type::now();
      if( remaining <= clock_type::duration::zero() ) {
         throw std::runtime_error( "operation deadline expired" );
      }
      return remaining;
   }

   struct request
   {
      tao::pq::task< int >& op;
      clock_type::time_point deadline;
      event_base* base;
      std::unique_ptr< event, decltype( &event_free ) > handle{ nullptr, event_free };
      std::exception_ptr error{};
      int answer = 0;

      static void on_ready( evutil_socket_t, short, void* data ) noexcept
      {
         static_cast< request* >( data )->advance();
      }

      void schedule( event* next, const timeval& timeout )
      {
         handle.reset( next );
         if( !handle ) {
            throw std::runtime_error( "event_new() failed" );
         }
         if( event_add( handle.get(), &timeout ) != 0 ) {
            throw std::runtime_error( "event_add() failed" );
         }
      }

      void advance() noexcept
      {
         // Release the one-shot event before polling can change the socket.
         handle.reset();
         try {
            check_deadline( deadline );
            const auto step = op.poll( tao::pq::stop_on_yield );
            check_deadline( deadline );
            if( step.completed() ) {
               answer = step.value();
               return;
            }
            if( step.yielded() ) {
               // A zero timeout schedules another turn without a socket.
               schedule( evtimer_new( base, on_ready, this ), timeval{} );
               return;
            }

            const auto interest = op.interest();
            const short events = ( interest.read ? EV_READ : 0 ) | ( interest.write ? EV_WRITE : 0 );

            // event_add() takes a relative timeout. Keep the original deadline.
            using namespace std::chrono;
            const auto remaining = ceil< microseconds >( check_deadline( deadline ) );
            const auto whole = duration_cast< seconds >( remaining );
            const timeval timeout{ whole.count(), static_cast< suseconds_t >( ( remaining - whole ).count() ) };
            schedule( event_new( base, interest.socket, events, on_ready, this ), timeout );
         }
         catch( ... ) {
            error = std::current_exception();
         }
      }
   };

   auto run( tao::pq::task< int > op, const clock_type::time_point deadline ) -> int
   {
      const std::unique_ptr< event_base, decltype( &event_base_free ) > base( event_base_new(), event_base_free );
      if( !base ) {
         throw std::runtime_error( "event_base_new() failed" );
      }

      request state{ op, deadline, base.get() };
      state.advance();
      // The private loop returns when no callback schedules another event.
      if( event_base_dispatch( base.get() ) < 0 ) {
         throw std::runtime_error( "event_base_dispatch() failed" );
      }
      if( state.error ) {
         std::rethrow_exception( state.error );
      }
      return state.answer;
   }
}  // namespace

#endif
