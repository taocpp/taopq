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

   template< typename Callback, typename Object, typename... Args >
   void invoke_log( const Callback& callback, const Object& object, Args&&... args ) noexcept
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
         callback( object, std::forward< Args >( args )... );
      }
      catch( ... ) {  // NOLINT(bugprone-empty-catch)
         // A logging failure must not change the outcome of an operation.
      }
      active_log_frame = frame.previous;
   }

   // Keep the selected group alive even if a callback replaces the logger.
   template< typename Group >
   class log_dispatch
   {
      std::shared_ptr< const Group > m_events;

   public:
      log_dispatch( const std::shared_ptr< const log >& logger, Group log::* group ) noexcept
         : m_events( logger, logger ? &( logger.get()->*group ) : nullptr )
      {}

      template< typename Event, typename... Args >
      void invoke( Event Group::* event, Args&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( m_events.get()->*event, std::forward< Args >( args )... );
         }
      }

      template< typename Event, typename... Args >
      void before( Event Group::* event, Args&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( ( m_events.get()->*event ).before, std::forward< Args >( args )... );
         }
      }

      template< typename Event, typename... Args >
      void result( Event Group::* event, Args&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( ( m_events.get()->*event ).result, std::forward< Args >( args )... );
         }
      }

      template< typename Event, typename Object, typename F, typename... Args >
      auto call( Event Group::* event, Object& object, F&& f, Args&&... args ) const
      {
         before( event, object, std::forward< Args >( args )... );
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
