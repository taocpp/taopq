// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection_pool.hpp>

#include <memory>
#include <string_view>
#include <utility>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/log.hpp>

namespace tao::pq
{
   auto connection_pool::v_create() const -> std::unique_ptr< pq::connection >
   {
      return std::make_unique< pq::connection >( pq::connection::private_key(), m_connection_info );
   }

   void connection_pool::v_on_return( pq::connection& c ) const noexcept
   {
      if( const auto log = log_handler() ) {
         internal::invoke_log( log->connection_pool.release, *this, c );
      }
      c.reset_notification_handler();
      c.m_notification_handlers.clear();
      c.reset_log_handler();
      c.reset_poll_callback();
   }

   void connection_pool::v_on_discard( pq::connection& c ) const noexcept
   {
      if( const auto log = log_handler() ) {
         internal::invoke_log( log->connection_pool.discard, *this, c );
      }
   }

   connection_pool::connection_pool( const private_key /*unused*/, const std::string_view connection_info )
      : m_connection_info( connection_info ),
        m_poll( internal::poll )
   {}

   auto connection_pool::connection() -> std::shared_ptr< pq::connection >
   {
      auto poll = m_poll;
      auto result = try_get();
      const auto log = log_handler();
      if( !result ) {
         if( log ) {
            internal::invoke_log( log->connection_pool.create, *this );
         }
         try {
            result = internal::pool< pq::connection >::create();
         }
         catch( ... ) {
            if( log ) {
               internal::invoke_log( log->connection_pool.create_failed, *this );
            }
            throw;
         }
         if( log ) {
            internal::invoke_log( log->connection_pool.create.result, *this, *result );
         }
      }
      if( m_timeout ) {
         result->set_timeout( *m_timeout );
      }
      else {
         result->reset_timeout();
      }
      result->set_poll_callback( std::move( poll ) );
      result->set_log_handler( log );
      if( log ) {
         internal::invoke_log( log->connection_pool.borrow, *this, *result );
      }
      return result;
   }

}  // namespace tao::pq
