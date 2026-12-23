// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/transaction_base.hpp>

#include <chrono>
#include <cstdio>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/result.hpp>

namespace tao::pq
{
   transaction_base::transaction_base( const std::shared_ptr< pq::connection >& connection ) noexcept
      : m_connection( connection )
   {}

   auto transaction_base::current_transaction() const noexcept -> transaction_base*&
   {
      return m_connection->m_current_transaction;
   }

   void transaction_base::check_order() const
   {
      if( !m_connection || this != current_transaction() ) {
         throw std::logic_error( "invalid transaction order" );
      }
   }

   void transaction_base::check_current_transaction() const
   {
      check_order();
      m_connection->check_not_dispatching();
   }

   void transaction_base::send_params( const internal::statement statement,
                                       const int n_params,
                                       const Oid types[],
                                       const char* const values[],
                                       const int lengths[],
                                       const int formats[] )
   {
      // Binding may run user code. Recheck ownership while the conversion guard is active.
      check_order();
      m_connection->send_params( statement, n_params, types, values, lengths, formats );
   }

   void transaction_base::check_pending_result( const bool allow_sync ) const
   {
      if( !m_connection->is_open() ) {
         m_connection->invalidate();
         throw pq::connection_error( "connection closed before reading result" );
      }
      if( const auto& pipeline = m_connection->m_pipeline ) {
         // A group with no commands left still has a synchronization marker.
         if( pipeline->groups.empty() ? pipeline->pending != 0 : ( allow_sync || pipeline->groups.front() != 0 ) ) {
            return;
         }
      }
      else if( m_pending_result ) {
         return;
      }
      throw std::logic_error( allow_sync ? "no pending result" : "no pending query" );
   }

   void transaction_base::set_single_row_mode()
   {
      const internal::nonblocking_guard cleanup( m_connection );
      const auto keep_alive = shared_from_this();
      check_current_transaction();
      check_pending_result( false );
      const auto set_mode = [ & ] { return PQsetSingleRowMode( m_connection->underlying_raw_ptr() ); };
      const auto result = internal::connection_log( m_connection->log_handler() ).call( &log::connection_t::set_single_row_mode, *m_connection, set_mode );
      if( result == 0 ) {
         throw pq::error( "unable to switch to single row mode" );
      }
      m_connection->m_streaming_mode = m_connection->pipeline_status() == pq::pipeline_status::off;
   }

   void transaction_base::set_chunk_mode( const int rows )
   {
      const internal::nonblocking_guard cleanup( m_connection );
      const auto keep_alive = shared_from_this();
      check_current_transaction();
      if( rows <= 0 ) {
         throw std::invalid_argument( "chunk size must be positive" );
      }
      check_pending_result( false );
      const auto set_mode = [ & ] { return PQsetChunkedRowsMode( m_connection->underlying_raw_ptr(), rows ); };
      const auto result = internal::connection_log( m_connection->log_handler() ).call( &log::connection_t::set_chunk_mode, *m_connection, set_mode, rows );
      if( result == 0 ) {
         throw pq::error( "unable to switch to chunk mode" );
      }
      m_connection->m_streaming_mode = m_connection->pipeline_status() == pq::pipeline_status::off;
   }

   auto transaction_base::get_result( const std::chrono::steady_clock::time_point start ) -> result
   {
      const auto keep_alive = shared_from_this();
      check_current_transaction();
      check_pending_result( true );
      const auto end = m_connection->operation_deadline( start );
      m_connection->check_deadline( end );
      return pq::result( read_result( std::move( m_connection->m_partial_result ), &end ).release() );
   }

   auto transaction_base::try_get_result() -> std::optional< result >
   {
      const internal::nonblocking_guard cleanup( m_connection );
      check_current_transaction();
      const auto c = m_connection;
      const internal::recursion_guard guard( c->m_nonblocking_read, "recursive nonblocking read" );
      const auto keep_alive = shared_from_this();
      check_pending_result( true );
      if( auto result = read_result( std::move( c->m_partial_result ), nullptr ) ) {
         return pq::result( result.release() );
      }
      return std::nullopt;
   }

   auto transaction_base::get_execute_result( const internal::deadline end ) -> result
   {
      auto result = m_connection->get_synchronous_result( end, "unable to obtain result" );
      return pq::result( read_result( std::move( result ), &end ).release() );
   }

   auto transaction_base::operation_deadline() const -> internal::deadline
   {
      check_current_transaction();
      return m_connection->operation_deadline();
   }

   auto transaction_base::in_pipeline() const noexcept -> bool
   {
      return m_connection->pipeline_status() != pipeline_status::off;
   }

   auto transaction_base::read_result( native_result result, const internal::deadline* end ) -> native_result
   {
      if( !m_connection->is_open() ) {
         m_connection->invalidate();
         throw pq::connection_error( "connection closed before reading result" );
      }
      if( !result ) {
         if( !m_connection->read_result( result, end ) ) {
            return result;
         }
         if( !result ) {
            throw pq::error( "unable to obtain result" );
         }
      }
      const auto status = PQresultStatus( result.get() );
      if( !end && ( status == PGRES_COPY_IN || status == PGRES_COPY_OUT || status == PGRES_COPY_BOTH ) ) {
         m_connection->invalidate();
         throw pq::error( "unexpected COPY during nonblocking result retrieval" );
      }
      switch( status ) {
         case PGRES_COPY_IN:
            result = m_connection->finish_copy( pq::connection::copy_end::abort, *end );
            break;

         case PGRES_COPY_OUT:
            std::ignore = m_connection->finish_copy( pq::connection::copy_end::cancel, *end );
            m_pending_result = false;
            throw pq::error( "unexpected COPY TO statement" );

         // A sync marker has no trailing empty result.
         case PGRES_PIPELINE_SYNC:
            if( !m_connection->m_pipeline || m_connection->m_pipeline->groups.empty() || m_connection->m_pipeline->groups.front() != 0 ) {
               m_connection->invalidate();
               throw pq::connection_error( "unexpected pipeline synchronization marker" );
            }
            m_connection->m_pipeline->groups.pop_front();
            return result;

         case PGRES_SINGLE_TUPLE:
         case PGRES_TUPLES_CHUNK:
            return result;

         default:
            if( !m_connection->advance_response( result, end ) ) {
               m_connection->m_partial_result = std::move( result );
               return { nullptr, &PQclear };
            }
      }

      // Construction can throw a SQL error even though the entire response was read.
      if( auto& pipeline = m_connection->m_pipeline ) {
         auto& pending = pipeline->groups.empty() ? pipeline->pending : pipeline->groups.front();
         // A deferred error at Sync has no corresponding command. The marker is still pending.
         if( pending != 0 ) {
            --pending;
         }
      }
      m_pending_result = false;
      return result;
   }

   void transaction_base::consume_pipeline_sync( const std::chrono::steady_clock::time_point start )
   {
      const auto keep_alive = shared_from_this();
      check_order();
      m_connection->check_pipeline();
      const auto& groups = m_connection->m_pipeline->groups;
      if( groups.empty() ) {
         throw std::logic_error( "no pipeline synchronization marker pending" );
      }
      if( groups.front() != 0 || m_connection->m_partial_result ) {
         throw std::logic_error( "cannot consume synchronization marker with pending command results" );
      }

      const auto end = m_connection->operation_deadline( start );
      m_connection->check_deadline( end );
      const auto result = read_result( { nullptr, &PQclear }, &end );
      const auto status = PQresultStatus( result.get() );
      if( status == PGRES_FATAL_ERROR ) {
         internal::throw_sqlstate( result.get() );
      }
      if( status != PGRES_PIPELINE_SYNC ) {
         throw pq::error( std::format( "unexpected result status: {}", PQresStatus( status ) ) );
      }
   }

}  // namespace tao::pq
