// Copyright (c) 2024-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/pipeline.hpp>

#include <format>
#include <memory>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/pipeline_status.hpp>
#include <tao/pq/transaction.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   using events = log::connection_t;

   auto pipeline::next() const noexcept -> next_result
   {
      if( m_groups.empty() ) {
         return ( m_pending != 0 ) ? next_result::command : next_result::none;
      }
      return ( m_groups.front() != 0 ) ? next_result::command : next_result::sync_boundary;
   }

   auto pipeline::has_pending_result() const noexcept -> bool
   {
      return ( next() != next_result::none ) && m_connection && m_connection->is_open();
   }

   auto pipeline::needs_sync() const noexcept -> bool
   {
      return m_needs_sync && m_connection && m_connection->is_open();
   }

   void pipeline::command_completed() noexcept
   {
      auto& remaining = m_groups.empty() ? m_pending : m_groups.front();
      // A deferred error at Sync has no corresponding command. The marker is still pending.
      if( remaining != 0 ) {
         --remaining;
      }
   }

   auto pipeline::sync_consumed() noexcept -> bool
   {
      if( next() != next_result::sync_boundary ) {
         return false;
      }
      m_groups.pop_front();
      return true;
   }

   auto connection::pipeline_status() const noexcept -> pq::pipeline_status
   {
      return static_cast< pq::pipeline_status >( PQpipelineStatus( m_pgconn.get() ) );
   }

   auto connection::pipeline() -> std::shared_ptr< pq::pipeline >
   {
      pq::transaction::check_root( *this );
      return std::make_shared< pq::pipeline >( pq::pipeline::private_key(), shared_from_this(), nullptr );
   }

   auto transaction::pipeline() -> std::shared_ptr< pq::pipeline >
   {
      check_query_access();
      return std::make_shared< pq::pipeline >( pq::pipeline::private_key(), m_connection, shared_from_this() );
   }

   pipeline::pipeline( const pipeline::private_key /*unused*/, const std::shared_ptr< pq::connection >& conn, std::shared_ptr< transaction > parent )
      : internal::query_state( conn, *this ),
        m_previous( std::move( parent ) )
   {
      auto& c = *m_connection;
      if( !c.is_open() ) {
         throw pq::connection_error( "cannot enter pipeline mode on a closed connection" );
      }
      if( c.effective_transaction_status() == transaction_status::active ) {
         throw std::logic_error( "cannot enter pipeline mode with pending results" );
      }
      if( c.m_streaming_mode ) {
         throw std::logic_error( "cannot enter pipeline mode after a streamed query; execute a regular query first" );
      }
      const auto result = internal::connection_log( c ).call( &events::enter_pipeline_mode, c, [ & ] { return PQenterPipelineMode( c.m_pgconn.get() ); } );
      if( result == 0 ) {
         throw pq::connection_error( internal::libpq_error_message( "PQenterPipelineMode()", c.error_message_raw() ) );
      }
      c.m_current_query = this;
   }

   pipeline::~pipeline()
   {
      try {
         finish();
      }
      catch( ... ) {
         // Never send a sync implicitly. Queued work may have side effects.
         m_connection->invalidate();
         internal::log_dispatch( *m_connection, &log::pipeline ).cleanup( *m_connection, &log::pipeline_t::destructor_finish_failed, *this );
         m_connection->m_current_query = m_previous.get();
      }
   }

   void pipeline::check_active() const
   {
      check_query_access();
      if( !m_connection->is_open() ) {
         throw pq::connection_error( "pipeline operation on a closed connection" );
      }
   }

   void pipeline::send_flush_request()
   {
      check_active();
      auto& c = *m_connection;
      const auto result = internal::connection_log( c ).call( &events::send_flush_request, c, [ & ] { return PQsendFlushRequest( c.m_pgconn.get() ); } );
      if( result == 0 ) {
         throw pq::connection_error( internal::libpq_error_message( "PQsendFlushRequest()", c.error_message_raw() ) );
      }
   }

   void pipeline::sync()
   {
      check_active();
      // Allocate before submission so a failed allocation leaves the group open for retry.
      m_groups.push_back( m_pending );
      auto& c = *m_connection;
      const auto result = internal::connection_log( c ).call( &events::pipeline_sync, c, [ & ] { return PQpipelineSync( c.m_pgconn.get() ); } );
      if( result == 0 ) {
         // A failed flush can leave it unclear whether the Sync was queued.
         try {
            throw pq::connection_error( internal::libpq_error_message( "PQpipelineSync()", c.error_message_raw() ) );
         }
         catch( ... ) {
            c.invalidate();
            throw;
         }
      }
      m_pending = 0;
      m_needs_sync = false;
   }

   void pipeline::consume_sync()
   {
      check_active();
      if( m_groups.empty() ) {
         throw std::logic_error( "no pipeline synchronization marker pending" );
      }
      if( ( next() != next_result::sync_boundary ) || m_connection->m_partial_result ) {
         throw std::logic_error( "cannot consume synchronization marker with pending command results" );
      }

      const auto end = m_connection->operation_deadline();
      m_connection->check_deadline( end );
      const auto result = read_query_result( {}, &end );
      const auto status = PQresultStatus( result.get() );
      if( status == PGRES_FATAL_ERROR ) {
         internal::throw_sqlstate( result.get() );
      }
      if( status != PGRES_PIPELINE_SYNC ) {
         throw pq::error( std::format( "unexpected result status: {}", PQresStatus( status ) ) );
      }
   }

   void pipeline::finish()
   {
      if( !m_connection ) {
         return;
      }
      const internal::nonblocking_guard cleanup( m_connection );
      check_active();
      if( m_needs_sync ) {
         throw std::logic_error( "cannot exit pipeline mode before synchronization" );
      }
      if( !m_groups.empty() ) {
         throw std::logic_error( "cannot exit pipeline mode with pending results" );
      }
      auto& c = *m_connection;
      const auto result = internal::connection_log( c ).call( &events::exit_pipeline_mode, c, [ & ] { return PQexitPipelineMode( c.m_pgconn.get() ); } );
      if( result == 0 ) {
         throw pq::connection_error( internal::libpq_error_message( "PQexitPipelineMode()", c.error_message_raw() ) );
      }
      c.m_current_query = m_previous.get();
      m_previous.reset();
      m_connection.reset();
   }

}  // namespace tao::pq
