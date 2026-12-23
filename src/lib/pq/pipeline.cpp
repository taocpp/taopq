// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/pipeline.hpp>

#include <chrono>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>

namespace tao::pq
{
   pipeline::pipeline( const pipeline::private_key /*unused*/, const std::shared_ptr< pq::connection >& connection )
      : transaction_base( connection ),
        m_previous( current_transaction()->shared_from_this() )
   {
      connection->enter_pipeline_mode_impl( true );
      current_transaction() = this;
   }

   pipeline::~pipeline()
   {
      const internal::nonblocking_guard cleanup( m_connection );
      try {
         finish_impl();
      }
      catch( ... ) {
         // Never send a sync implicitly. Queued work may have side effects.
         m_connection->invalidate();
         internal::log_dispatch( m_connection->log_handler(), &log::pipeline ).cleanup( *m_connection, &log::pipeline_t::destructor_finish_failed, *this );
         current_transaction() = m_previous.get();
      }
   }

   void pipeline::send_flush_request()
   {
      const internal::nonblocking_guard cleanup( m_connection );
      const auto keep_alive = shared_from_this();
      check_current_transaction();
      connection()->send_flush_request();
   }

   void pipeline::sync()
   {
      const internal::nonblocking_guard cleanup( m_connection );
      const auto keep_alive = shared_from_this();
      check_current_transaction();
      connection()->pipeline_sync();
   }

   void pipeline::consume_sync( const std::chrono::steady_clock::time_point start )
   {
      consume_pipeline_sync( start );
   }

   void pipeline::finish()
   {
      const internal::nonblocking_guard cleanup( m_connection );
      const auto keep_alive = shared_from_this();
      finish_impl();
   }

   void pipeline::finish_impl()
   {
      if( m_previous ) {
         check_current_transaction();
         connection()->exit_pipeline_mode_impl( true );
         current_transaction() = m_previous.get();
         m_previous.reset();
         m_connection.reset();
      }
   }

}  // namespace tao::pq
