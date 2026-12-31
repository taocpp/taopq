// Copyright (c) 2024-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_LOG_HPP
#define TAO_PQ_INTERNAL_LOG_HPP

#include <concepts>
#include <memory>
#include <type_traits>
#include <utility>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/log.hpp>

namespace tao::pq::internal
{
   template< typename C, typename O, typename... As >
   void invoke_log( const C& callback, const O& object, As&&... args ) noexcept
   {
      if( !callback ) {
         return;
      }
      // Keep the guard active while destroying a discarded exception.
      const auto invoke = [ & ]() noexcept {
         try {
            callback( object, std::forward< As >( args )... );
         }
         catch( ... ) {
            // A logging failure must not change the outcome of an operation.
         }
      };
      if constexpr( std::same_as< O, connection > ) {
         const callback_guard guard( object );
         invoke();
      }
      else if constexpr( std::same_as< C, log::connection_pool_t::connection_event_t > ) {
         // Pool lifecycle events can also expose an individual connection.
         const callback_guard guard( args... );
         invoke();
      }
      else {
         invoke();
      }
   }

   template< typename G >
   concept pool_log_group = std::same_as< G, log::connection_pool_t >;

   template< typename G >
   class log_dispatch
   {
      // Only a pool can replace its logger during dispatch.
      std::conditional_t< pool_log_group< G >, std::shared_ptr< const G >, const G* > m_events;

   public:
      log_dispatch( const connection& c, G log::* group ) noexcept
         requires( !pool_log_group< G > )
         : m_events( c.m_log ? &( c.m_log.get()->*group ) : nullptr )
      {}

      log_dispatch( const std::shared_ptr< const log >& logger, G log::* group ) noexcept
         requires pool_log_group< G >
         : m_events( logger, logger ? &( logger.get()->*group ) : nullptr )
      {}

      template< typename E, typename... As >
      void invoke( E G::* event, As&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( ( *m_events ).*event, std::forward< As >( args )... );
         }
      }

      // Cleanup callbacks receive the transaction, pipeline or transfer as their object.
      template< typename E, typename O >
      void cleanup( const connection& c, E G::* event, const O& object ) const noexcept
      {
         if( m_events && ( *m_events ).*event ) {
            const callback_guard guard( c );
            invoke_log( ( *m_events ).*event, object );
         }
      }

      template< typename E >
      [[nodiscard]] auto has_before( E G::* event ) const noexcept -> bool
      {
         return m_events && ( ( *m_events ).*event ).before;
      }

      template< typename E, typename... As >
      void before( E G::* event, As&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( ( ( *m_events ).*event ).before, std::forward< As >( args )... );
         }
      }

      template< typename E, typename... As >
      void result( E G::* event, As&&... args ) const noexcept
      {
         if( m_events ) {
            invoke_log( ( ( *m_events ).*event ).result, std::forward< As >( args )... );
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

   [[nodiscard]] inline auto connection_log( const connection& c ) noexcept
   {
      return log_dispatch( c, &log::connection );
   }

}  // namespace tao::pq::internal

#endif
