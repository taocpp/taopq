// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_LIBEVENT_WAIT_HPP
#define TAOPQ_INTEGRATION_LIBEVENT_WAIT_HPP

#include <chrono>
#include <memory>
#include <stdexcept>

#include <event2/event.h>

#include <tao/pq/socket_interest.hpp>

namespace
{
   struct socket_wait
   {
      event_base* base;
      std::chrono::steady_clock::time_point deadline;
      std::unique_ptr< event, decltype( &event_free ) > handle{ nullptr, event_free };

      auto check_deadline() const -> std::chrono::microseconds
      {
         const auto remaining = deadline - std::chrono::steady_clock::now();
         if( remaining <= std::chrono::seconds::zero() ) {
            throw std::runtime_error( "operation deadline expired" );
         }
         return std::chrono::ceil< std::chrono::microseconds >( remaining );
      }

      void resume()
      {
         handle.reset();
         // Readiness and timeout can coincide. Check the clock on every wakeup.
         check_deadline();
      }

      void watch( const tao::pq::socket_interest interest, const event_callback_fn callback, void* data )
      {
         // Without EV_PERSIST the event stops watching before the callback runs.
         const short events = ( interest.read ? EV_READ : 0 ) | ( interest.write ? EV_WRITE : 0 );
         handle.reset( event_new( base, interest.socket, events, callback, data ) );
         if( !handle ) {
            throw std::runtime_error( "event_new() failed" );
         }

         // event_add() takes a relative timeout. Keep the original deadline.
         const auto remaining = check_deadline();
         const auto seconds = std::chrono::duration_cast< std::chrono::seconds >( remaining );
         const timeval timeout{ seconds.count(), static_cast< suseconds_t >( ( remaining - seconds ).count() ) };
         if( event_add( handle.get(), &timeout ) != 0 ) {
            throw std::runtime_error( "event_add() failed" );
         }
      }
   };
}  // namespace

#endif
