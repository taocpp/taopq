// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXPERIMENTAL_LIBEVENT_HPP
#define TAO_PQ_EXPERIMENTAL_LIBEVENT_HPP

#include <chrono>
#include <memory>
#include <stdexcept>

#include <event2/event.h>

#include <tao/pq/experimental/task_group.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq::internal
{
   class libevent_registration
   {
      event_base* m_base;
      group_request& m_receiver;
      std::unique_ptr< event, decltype( &event_free ) > m_event{ nullptr, event_free };

      static void dispatch( const evutil_socket_t fd, const short events, void* data ) noexcept
      {
         auto& receiver = *static_cast< group_request* >( data );
         // The zero-delay continuation also reports EV_TIMEOUT.
         if( ( fd != -1 ) && ( events == EV_TIMEOUT ) ) {
            receiver.timeout();
         }
         else {
            receiver.ready();
         }
      }

      void arm( const evutil_socket_t fd, const short events, const timeval* delay )
      {
         m_event.reset( event_new( m_base, fd, events, dispatch, &m_receiver ) );
         if( !m_event ) {
            throw std::runtime_error( "event_new() failed" );
         }
         if( event_add( m_event.get(), delay ) != 0 ) {
            throw std::runtime_error( "event_add() failed" );
         }
      }

   public:
      using context_type = event_base*;

      libevent_registration( context_type base, group_request& receiver ) noexcept
         : m_base( base ),
           m_receiver( receiver )
      {}

      void schedule()
      {
         const timeval zero{};
         arm( -1, 0, &zero );
      }

      void watch( const socket_interest interest, const group_deadline deadline )
      {
         timeval delay{};
         if( deadline ) {
            using namespace std::chrono;
            const auto remaining = ceil< microseconds >( *deadline - group_clock::now() );
            if( remaining > 0us ) {
               const auto whole = duration_cast< seconds >( remaining );
               delay = { whole.count(), static_cast< suseconds_t >( ( remaining - whole ).count() ) };
            }
         }
         const short events = ( interest.read ? EV_READ : 0 ) | ( interest.write ? EV_WRITE : 0 );
         arm( interest.socket, events, deadline ? &delay : nullptr );
      }

      void stop() noexcept
      {
         m_event.reset();
      }
   };

}  // namespace tao::pq::internal

namespace tao::pq::libevent
{
   using task_group = internal::basic_task_group< internal::libevent_registration >;

}  // namespace tao::pq::libevent

#endif
