// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXPERIMENTAL_LIBUV_HPP
#define TAO_PQ_EXPERIMENTAL_LIBUV_HPP

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <memory>
#include <stdexcept>

#include <uv.h>

#include <tao/pq/experimental/task_group.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq::internal
{
   class libuv_registration
   {
      // Only native handle storage survives abandonment. No close callback
      // needs the receiver, the group or any application data.
      struct close_handle
      {
         template< typename Handle >
         void operator()( Handle* handle ) const noexcept
         {
            handle->data = nullptr;
            uv_close( reinterpret_cast< uv_handle_t* >( handle ), []( uv_handle_t* closed ) {
               delete reinterpret_cast< Handle* >( closed );
            } );
         }
      };

      uv_loop_t* m_loop;
      group_request& m_receiver;
      std::unique_ptr< uv_idle_t, close_handle > m_idle;
      std::unique_ptr< uv_timer_t, close_handle > m_timer;
      std::unique_ptr< uv_poll_t, close_handle > m_poll;

      static void check( const char* operation, const int status )
      {
         if( status < 0 ) {
            throw std::runtime_error( std::format( "{}: {}", operation, uv_strerror( status ) ) );
         }
      }

      static void on_ready( uv_poll_t* handle, const int status, int ) noexcept
      {
         auto& receiver = *static_cast< group_request* >( handle->data );
         try {
            check( "uv_poll callback", status );
         }
         catch( ... ) {
            receiver.fail( std::current_exception() );
            return;
         }
         receiver.ready();
      }

   public:
      using context_type = uv_loop_t*;

      libuv_registration( context_type loop, group_request& receiver ) noexcept
         : m_loop( loop ),
           m_receiver( receiver )
      {}

      void schedule()
      {
         if( !m_idle ) {
            auto idle = std::make_unique< uv_idle_t >();
            check( "uv_idle_init", uv_idle_init( m_loop, idle.get() ) );
            m_idle.reset( idle.release() );
            m_idle->data = &m_receiver;
         }
         const auto on_idle = []( uv_idle_t* handle ) {
            static_cast< group_request* >( handle->data )->ready();
         };
         check( "uv_idle_start", uv_idle_start( m_idle.get(), on_idle ) );
      }

      void watch( const socket_interest interest, const group_deadline deadline )
      {
         auto poll = std::make_unique< uv_poll_t >();
         check( "uv_poll_init_socket", uv_poll_init_socket( m_loop, poll.get(), interest.socket ) );
         m_poll.reset( poll.release() );
         m_poll->data = &m_receiver;
         const int events = ( interest.read ? UV_READABLE : 0 ) | ( interest.write ? UV_WRITABLE : 0 );
         check( "uv_poll_start", uv_poll_start( m_poll.get(), events, on_ready ) );

         if( deadline ) {
            if( !m_timer ) {
               auto timer = std::make_unique< uv_timer_t >();
               check( "uv_timer_init", uv_timer_init( m_loop, timer.get() ) );
               m_timer.reset( timer.release() );
               m_timer->data = &m_receiver;
            }
            using namespace std::chrono;
            uv_update_time( m_loop );
            const auto delay = std::max( 0ms, ceil< milliseconds >( *deadline - group_clock::now() ) );
            const auto on_timeout = []( uv_timer_t* handle ) {
               static_cast< group_request* >( handle->data )->timeout();
            };
            check( "uv_timer_start", uv_timer_start( m_timer.get(), on_timeout, static_cast< std::uint64_t >( delay.count() ), 0 ) );
         }
      }

      void stop() noexcept
      {
         m_poll.reset();
         if( m_idle ) {
            uv_idle_stop( m_idle.get() );
         }
         if( m_timer ) {
            uv_timer_stop( m_timer.get() );
         }
      }
   };

}  // namespace tao::pq::internal

namespace tao::pq::libuv
{
   using task_group = internal::basic_task_group< internal::libuv_registration >;

}  // namespace tao::pq::libuv

#endif
