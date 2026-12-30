// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/pipeline.hpp>

#include <cassert>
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

namespace tao::pq
{
   using events = log::connection_t;

   auto connection::pipeline_state::next() const noexcept -> next_result
   {
      if( m_groups.empty() ) {
         return ( m_pending != 0 ) ? next_result::command : next_result::none;
      }
      return ( m_groups.front() != 0 ) ? next_result::command : next_result::sync_boundary;
   }

   void connection::pipeline_state::command_sent() noexcept
   {
      ++m_pending;
      m_needs_sync = true;
   }

   void connection::pipeline_state::command_completed() noexcept
   {
      auto& remaining = m_groups.empty() ? m_pending : m_groups.front();
      // A deferred error at Sync has no corresponding command. The marker is still pending.
      if( remaining != 0 ) {
         --remaining;
      }
   }

   void connection::pipeline_state::prepare_sync()
   {
      // Allocate before submission so a failed allocation leaves the group open for retry.
      m_groups.push_back( m_pending );
   }

   void connection::pipeline_state::sync_sent() noexcept
   {
      m_pending = 0;
      m_needs_sync = false;
   }

   void connection::pipeline_state::sync_consumed() noexcept
   {
      assert( next() == next_result::sync_boundary );
      m_groups.pop_front();
   }

   auto connection::pipeline_status() const noexcept -> pq::pipeline_status
   {
      return static_cast< pq::pipeline_status >( PQpipelineStatus( m_pgconn.get() ) );
   }

   void connection::enter_pipeline_mode()
   {
      enter_pipeline_mode_impl( false );
   }

   void connection::enter_pipeline_mode_impl( const bool managed )
   {
      check_protocol_access();
      if( !is_open() ) {
         throw pq::connection_error( "cannot enter pipeline mode on a closed connection" );
      }
      const auto command = current_command_state();
      if( m_pipeline || command.pipelined ) {
         if( !managed && m_pipeline && !m_pipeline->managed() ) {
            return;
         }
         throw std::logic_error( "pipeline mode already active" );
      }
      if( command.pending() ) {
         throw std::logic_error( "cannot enter pipeline mode with pending results" );
      }
      if( m_streaming_mode ) {
         throw std::logic_error( "cannot enter pipeline mode after a streamed query; execute a regular query first" );
      }
      auto state = std::make_unique< pipeline_state >( managed );
      const auto result = internal::connection_log( *this ).call( &events::enter_pipeline_mode, *this, [ & ] {
         const auto entered = PQenterPipelineMode( m_pgconn.get() );
         if( entered != 0 ) {
            m_pipeline = std::move( state );
         }
         return entered;
      } );
      if( result == 0 ) {
         throw pq::connection_error( internal::libpq_error_message( "PQenterPipelineMode()", error_message_raw() ) );
      }
   }

   void connection::exit_pipeline_mode()
   {
      exit_pipeline_mode_impl( false );
   }

   void connection::exit_pipeline_mode_impl( const bool managed )
   {
      check_protocol_access();
      if( !is_open() ) {
         throw pq::connection_error( "cannot exit pipeline mode on a closed connection" );
      }
      if( !m_pipeline && ( pipeline_status() == pq::pipeline_status::off ) && !managed ) {
         return;
      }
      if( !m_pipeline || ( m_pipeline->managed() != managed ) ) {
         throw std::logic_error( "cannot exit pipeline mode owned by another caller" );
      }
      if( m_pipeline->needs_sync() ) {
         throw std::logic_error( "cannot exit pipeline mode before synchronization" );
      }
      if( m_pipeline->has_sync() ) {
         throw std::logic_error( "cannot exit pipeline mode with pending results" );
      }
      const auto result = internal::connection_log( *this ).call( &events::exit_pipeline_mode, *this, [ & ] { return PQexitPipelineMode( m_pgconn.get() ); } );
      if( result == 0 ) {
         throw pq::connection_error( internal::libpq_error_message( "PQexitPipelineMode()", error_message_raw() ) );
      }
      m_pipeline.reset();
   }

   void connection::check_pipeline() const
   {
      check_protocol_access();
      if( !is_open() ) {
         throw pq::connection_error( "pipeline operation on a closed connection" );
      }
      if( !m_pipeline || ( pipeline_status() == pq::pipeline_status::off ) ) {
         throw std::logic_error( "operation requires pipeline mode" );
      }
   }

   void connection::send_flush_request()
   {
      check_pipeline();
      const auto result = internal::connection_log( *this ).call( &events::send_flush_request, *this, [ this ] { return PQsendFlushRequest( m_pgconn.get() ); } );
      if( result == 0 ) {
         throw pq::connection_error( internal::libpq_error_message( "PQsendFlushRequest()", error_message_raw() ) );
      }
   }

   void connection::pipeline_sync()
   {
      check_pipeline();
      m_pipeline->prepare_sync();
      const auto result = internal::connection_log( *this ).call( &events::pipeline_sync, *this, [ this ] {
         if( !m_pgconn ) {
            throw pq::connection_error( "connection closed before pipeline sync" );
         }
         const auto sent = PQpipelineSync( m_pgconn.get() );
         if( sent != 0 ) {
            m_pipeline->sync_sent();
         }
         return sent;
      } );
      if( result == 0 ) {
         // A failed flush can leave it unclear whether the Sync was queued.
         try {
            throw pq::connection_error( internal::libpq_error_message( "PQpipelineSync()", error_message_raw() ) );
         }
         catch( ... ) {
            invalidate();
            throw;
         }
      }
   }

   auto connection::pipeline() -> std::shared_ptr< pq::pipeline >
   {
      return direct()->pipeline();
   }

   auto transaction::pipeline() -> std::shared_ptr< pq::pipeline >
   {
      check_current_transaction();
      return std::make_shared< pq::pipeline >( pq::pipeline::private_key(), shared_from_this() );
   }

   pipeline::pipeline( const pipeline::private_key /*unused*/, std::shared_ptr< transaction > parent )
      : internal::query_state( parent->m_connection, nullptr ),
        m_previous( std::move( parent ) )
   {
      m_connection->enter_pipeline_mode_impl( true );
      m_connection->m_current_query = this;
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
         internal::log_dispatch( *m_connection, &log::pipeline ).cleanup( *m_connection, &log::pipeline_t::destructor_finish_failed, *this );
         m_connection->m_current_query = m_previous.get();
      }
   }

   void pipeline::send_flush_request()
   {
      check_order();
      m_connection->send_flush_request();
   }

   void pipeline::sync()
   {
      check_order();
      m_connection->pipeline_sync();
   }

   void pipeline::consume_sync()
   {
      consume_pipeline_sync();
   }

   void pipeline::finish()
   {
      const internal::nonblocking_guard cleanup( m_connection );
      finish_impl();
   }

   void pipeline::finish_impl()
   {
      if( m_previous ) {
         check_current_transaction();
         m_connection->exit_pipeline_mode_impl( true );
         m_connection->m_current_query = m_previous.get();
         m_previous.reset();
         m_connection.reset();
      }
   }

}  // namespace tao::pq
