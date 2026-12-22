// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection_pool.hpp>

#include <memory>
#include <string_view>
#include <utility>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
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
      if( c.m_streaming_mode || !c.is_idle() || c.pipeline_status() != pipeline_status::off ) {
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

   connection_pool::connection_pool( const private_key /*unused*/, const std::string_view connection_info, connection_pool_options options )
      : internal::pool< pq::connection >( options.max_connections, options.max_idle_connections ),
        m_connection_info( connection_info ),
        m_options( std::move( options ) ),
        m_poll( internal::poll )
   {}

   auto connection_pool::connection() -> std::shared_ptr< pq::connection >
   {
      auto poll = m_poll;
      std::shared_ptr< pq::connection > result;
      const auto snapshot = log_handler();
      const internal::log_dispatch logger( snapshot, &log::connection_pool );
      const auto configure = [ & ]( pq::connection& c ) {
         if( m_timeout ) {
            c.set_timeout( *m_timeout );
         }
         else {
            c.reset_timeout();
         }
         c.set_poll_callback( std::move( poll ) );
         c.set_log_handler( snapshot );
      };
      bool creating = false;
      const auto before = [ & ] {
         creating = true;
         logger.before( &log::connection_pool_t::create, *this );
      };
      const auto initialize = [ & ]( pq::connection& c ) {
         configure( c );
         if( m_options.initialize ) {
            m_options.initialize( c );
         }
      };
      try {
         result = acquire( before, initialize );
         if( !result ) {
            throw pq::error( "new connection failed pool validation" );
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
         configure( *result );
      }
      logger.invoke( &log::connection_pool_t::borrow, *this, *result );
      return result;
   }

}  // namespace tao::pq
