// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_LOG_HPP
#define TAO_PQ_INTERNAL_LOG_HPP

#include <concepts>
#include <memory>
#include <utility>

#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/log.hpp>

namespace tao::pq::internal
{
   // Stack-local entries keep recursion checks allocation-free during cleanup.
   struct log_frame
   {
      static inline thread_local const log_frame* active = nullptr;

      const void* callback;
      const void* object;
      const log_frame* previous;

      log_frame( const void* in_callback, const void* in_object ) noexcept
         : callback( in_callback ),
           object( in_object ),
           previous( std::exchange( active, this ) )
      {}

      ~log_frame()
      {
         active = previous;
      }

      log_frame( const log_frame& ) = delete;
      log_frame( log_frame&& ) = delete;
      void operator=( const log_frame& ) = delete;
      void operator=( log_frame&& ) = delete;
   };

   template< typename C, typename O, typename... As >
   void invoke_log( const C& callback, const O& object, As&&... args ) noexcept
   {
      if( !callback ) {
         return;
      }
      for( auto* p = log_frame::active; p; p = p->previous ) {
         if( p->callback == std::addressof( callback ) && p->object == std::addressof( object ) ) {
            return;
         }
      }
      const log_frame frame( std::addressof( callback ), std::addressof( object ) );
      try {
         if constexpr( std::same_as< O, connection > ) {
            const callback_guard guard( object );
            callback( object, std::forward< As >( args )... );
         }
         else if constexpr( std::same_as< C, log::connection_pool_t::connection_event_t > ) {
            // Pool lifecycle events can also expose an individual connection.
            const callback_guard guard( args... );
            callback( object, std::forward< As >( args )... );
         }
         else {
            callback( object, std::forward< As >( args )... );
         }
      }
      catch( ... ) {
         // A logging failure must not change the outcome of an operation.
         return;
      }
   }

   // Keep the selected group alive even if a callback replaces the logger.
   template< typename G >
   class log_dispatch
   {
      std::shared_ptr< const G > m_events;

   public:
      log_dispatch( const std::shared_ptr< const log >& logger, G log::* group ) noexcept
         : m_events( logger, logger ? &( logger.get()->*group ) : nullptr )
      {}

      template< typename E, typename... As >
      void invoke( E G::* event, As&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( m_events.get()->*event, std::forward< As >( args )... );
         }
      }

      // Cleanup callbacks receive the transaction, pipeline or transfer as their object.
      template< typename E, typename O >
      void cleanup( const connection& c, E G::* event, const O& object ) const noexcept
      {
         if( m_events && m_events.get()->*event ) {
            const callback_guard guard( c );
            invoke_log( m_events.get()->*event, object );
         }
      }

      template< typename E, typename... As >
      void before( E G::* event, As&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( ( m_events.get()->*event ).before, std::forward< As >( args )... );
         }
      }

      template< typename E, typename... As >
      void result( E G::* event, As&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( ( m_events.get()->*event ).result, std::forward< As >( args )... );
         }
      }

      template< typename E, typename O, typename F, typename... As >
      auto call( E G::* event, O& object, F&& f, As&&... args ) const
      {
         before( event, object, std::forward< As >( args )... );
         const auto value = std::forward< F >( f )();
         result( event, object, value );
         return value;
      }
   };

   [[nodiscard]] inline auto connection_log( const std::shared_ptr< const log >& logger ) noexcept
   {
      return log_dispatch( logger, &log::connection );
   }

}  // namespace tao::pq::internal

#endif
