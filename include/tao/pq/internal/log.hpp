// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_LOG_HPP
#define TAO_PQ_INTERNAL_LOG_HPP

#include <memory>
#include <utility>

#include <tao/pq/log.hpp>

namespace tao::pq::internal
{
   // Stack-local entries keep recursion checks allocation-free during cleanup.
   struct log_frame
   {
      const void* callback;
      const void* object;
      const log_frame* previous;
   };

   inline thread_local const log_frame* active_log_frame = nullptr;

   template< typename C, typename O, typename... As >
   void invoke_log( const C& callback, const O& object, As&&... args ) noexcept
   {
      if( !callback ) {
         return;
      }
      const log_frame frame{ std::addressof( callback ), std::addressof( object ), active_log_frame };
      for( auto* p = frame.previous; p; p = p->previous ) {
         if( p->callback == frame.callback && p->object == frame.object ) {
            return;
         }
      }
      active_log_frame = &frame;
      try {
         callback( object, std::forward< As >( args )... );
      }
      catch( ... ) {  // NOLINT(bugprone-empty-catch)
         // A logging failure must not change the outcome of an operation.
      }
      active_log_frame = frame.previous;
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
