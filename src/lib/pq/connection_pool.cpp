// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection_pool.hpp>

#include <functional>
#include <memory>
#include <string_view>
#include <utility>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/poll.hpp>

namespace tao::pq
{
   auto connection_pool::v_create() const -> std::unique_ptr< pq::connection >
   {
      return std::make_unique< pq::connection >( pq::connection::private_key(), m_connection_info );
   }

   auto connection_pool::v_is_valid( pq::connection& c ) const noexcept -> bool
   {
      if( c.m_discard_on_return || c.m_streaming_mode || !c.is_idle() || c.pipeline_status() != pipeline_status::off ) {
         return false;
      }
      try {
         return !m_options.validate || m_options.validate( c );
      }
      catch( ... ) {
         internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::validation_failed, *this, c );
         return false;
      }
   }

   void connection_pool::v_on_return( pq::connection& c ) const noexcept
   {
      internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::release, *this, c );
      clear_callbacks( c );
   }

   void connection_pool::clear_callbacks( pq::connection& c ) noexcept
   {
      c.reset_notification_handler();
      c.m_notification_handlers.clear();
      c.m_notification_exception = nullptr;
      c.reset_log_handler();
      c.reset_poll_callback();
   }

   void connection_pool::v_on_discard( pq::connection& c ) const noexcept
   {
      internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::discard, *this, c );
   }

   void connection_pool::v_on_change() const noexcept
   {
      if( m_options.on_change ) {
         try {
            m_options.on_change();
         }
         catch( ... ) {
            internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::on_change_failed, *this );
         }
      }
   }

   connection_pool::connection_pool( const private_key /*unused*/, const std::string_view connection_info, connection_pool_options options )
      : internal::pool< pq::connection >( options.max_connections, options.max_idle_connections ),
        m_connection_info( connection_info ),
        m_options( std::move( options ) ),
        m_poll( internal::poll )
   {}

   void connection_pool::configure( pq::connection& c, std::function< poll::callback > poll, const std::shared_ptr< const pq::log >& snapshot ) const
   {
      c.m_timeout = m_timeout;
      c.set_poll_callback( std::move( poll ) );
      c.set_log_handler( snapshot );
   }

   auto connection_pool::connection() -> std::shared_ptr< pq::connection >
   {
      return borrow( checkout::allow_creation );
   }

   auto connection_pool::try_borrow() -> std::shared_ptr< pq::connection >
   {
      // Avoid copying the polling callback when there is nothing to borrow.
      if( empty() ) {
         return {};
      }
      return borrow( checkout::idle_only );
   }

   auto connection_pool::borrow( const checkout mode ) -> std::shared_ptr< pq::connection >
   {
      auto poll = m_poll;
      std::shared_ptr< pq::connection > result;
      const auto snapshot = log_handler();
      const internal::log_dispatch logger( snapshot, &log::connection_pool );
      bool creating = false;
      const auto before = [ & ] {
         creating = true;
         logger.before( &log::connection_pool_t::create, *this );
      };
      const auto initialize = [ & ]( pq::connection& c ) {
         configure( c, std::move( poll ), snapshot );
         if( m_options.initialize ) {
            m_options.initialize( c );
         }
      };
      try {
         result = acquire( mode, before, initialize );
         if( !result ) {
            return {};
         }
      }
      catch( ... ) {
         if( creating ) {
            logger.invoke( &log::connection_pool_t::create_failed, *this );
         }
         throw;
      }
      if( creating ) {
         logger.result( &log::connection_pool_t::create, *this, *result );
      }
      else {
         configure( *result, std::move( poll ), snapshot );
      }
      logger.invoke( &log::connection_pool_t::borrow, *this, *result );
      return result;
   }

   auto connection_pool::add_connection() -> bool
   {
      const auto snapshot = log_handler();
      const internal::log_dispatch logger( snapshot, &log::connection_pool );
      const auto before = [ & ] { logger.before( &log::connection_pool_t::create, *this ); };
      const auto initialize = [ & ]( pq::connection& c ) {
         configure( c, m_poll, snapshot );
         if( m_options.initialize ) {
            m_options.initialize( c );
         }
      };
      const auto ready = [ & ]( pq::connection& c ) {
         logger.result( &log::connection_pool_t::create, *this, c );
         clear_callbacks( c );
      };
      try {
         return add_idle( before, initialize, ready );
      }
      catch( ... ) {
         logger.invoke( &log::connection_pool_t::create_failed, *this );
         throw;
      }
   }

}  // namespace tao::pq
