// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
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
   using clock_type = std::chrono::steady_clock;

   struct socket_wait
   {
      event_base* base;
      clock_type::time_point deadline;
      std::unique_ptr< event, decltype( &event_free ) > handle{ nullptr, event_free };

      auto check_deadline() const -> clock_type::duration
      {
         const auto now = clock_type::now();
         if( now >= deadline ) {
            throw std::runtime_error( "operation deadline expired" );
         }
         return deadline - now;
      }

      void arm() const
      {
         using namespace std::chrono;

         // event_add() takes a relative timeout. Keep the original deadline.
         const auto remaining = ceil< microseconds >( check_deadline() );
         const auto whole = duration_cast< seconds >( remaining );
         const timeval timeout{ whole.count(), static_cast< suseconds_t >( ( remaining - whole ).count() ) };
         if( event_add( handle.get(), &timeout ) != 0 ) {
            throw std::runtime_error( "event_add() failed" );
         }
      }

      [[nodiscard]] auto resume( const short events ) -> bool
      {
         if( events == EV_TIMEOUT ) {
            // An early timeout gives us no socket readiness. Repeat the same wait.
            arm();
            return false;
         }
         handle.reset();
         // Readiness and timeout can coincide. Check the clock on every wakeup.
         check_deadline();
         return true;
      }

      void watch( const tao::pq::socket_interest interest, const event_callback_fn callback, void* data )
      {
         // Without EV_PERSIST the event stops watching before the callback runs.
         const short events = ( interest.read ? EV_READ : 0 ) | ( interest.write ? EV_WRITE : 0 );
         handle.reset( event_new( base, interest.socket, events, callback, data ) );
         if( !handle ) {
            throw std::runtime_error( "event_new() failed" );
         }

         arm();
      }
   };
}  // namespace

#endif
