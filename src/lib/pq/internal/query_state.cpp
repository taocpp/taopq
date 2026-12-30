// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/query_state.hpp>

#include <cstddef>
#include <cstdio>
#include <format>
#include <memory>
#include <memory_resource>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/query_stream.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/transaction.hpp>

namespace tao::pq::internal
{
   submission_buffer::submission_buffer( const std::size_t columns, const std::size_t bindings )
      : m_heap( ( columns > inline_columns ) ? ::operator new( submission_bytes( columns, bindings ) ) : nullptr ),
        m_resource( m_heap ? m_heap.get() : m_local, m_heap ? submission_bytes( columns, bindings ) : sizeof( m_local ), std::pmr::new_delete_resource() )
   {
      storage.reserve( columns, bindings, PQ_QUERY_PARAM_MAX_LIMIT );
   }

   query_state::query_state( const std::shared_ptr< pq::connection >& connection, pq::transaction* owner ) noexcept
      : m_connection( connection ), m_owner( owner )
   {}

   auto query_state::retain_transaction() const -> std::shared_ptr< pq::transaction >
   {
      if( !m_owner ) {
         throw std::logic_error( "prepared command on pipeline" );
      }
      return m_owner->shared_from_this();
   }

   void query_state::check_order() const
   {
      if( !m_connection ) {
         throw std::logic_error( m_owner ? "transaction is already finished" : "pipeline is already finished" );
      }
      if( this != m_connection->m_current_query ) {
         throw std::logic_error( std::format( "finish the current {} before using its parent transaction", m_connection->current_owner_description() ) );
      }
   }

   void query_state::check_current_transaction() const
   {
      check_order();
      m_connection->check_protocol_access();
   }

   void query_state::send_params( const statement statement,
                                  const int n_params,
                                  const Oid types[],
                                  const char* const values[],
                                  const int lengths[],
                                  const int formats[] )
   {
      m_connection->send_params( statement, n_params, types, values, lengths, formats );
   }

   void query_state::check_pending_result( const bool allow_sync ) const
   {
      if( !m_connection->is_open() ) {
         m_connection->invalidate();
         throw pq::connection_error( "connection closed before reading result" );
      }
      if( const auto& pipeline = m_connection->m_pipeline ) {
         using next_result = pq::connection::pipeline_state::next_result;
         const auto next = pipeline->next();
         if( ( next == next_result::command ) || ( allow_sync && ( next == next_result::sync_boundary ) ) ) {
            return;
         }
      }
      else if( m_pending_result ) {
         return;
      }
      throw std::logic_error( allow_sync ? "no pending result" : "no pending query" );
   }

   void query_state::set_single_row_mode()
   {
      check_current_transaction();
      check_pending_result( false );
      const auto set_mode = [ & ] { return PQsetSingleRowMode( m_connection->underlying_raw_ptr() ); };
      const auto result = connection_log( *m_connection ).call( &log::connection_t::set_single_row_mode, *m_connection, set_mode );
      if( result == 0 ) {
         throw pq::error( "unable to switch to single row mode" );
      }
      m_connection->m_streaming_mode = ( m_connection->pipeline_status() == pq::pipeline_status::off );
   }

   auto query_state::checked_rows_per_chunk( const stream_options options ) -> int
   {
      if( options.rows_per_chunk <= 0 ) {
         throw std::invalid_argument( "rows_per_chunk must be positive" );
      }
      return options.rows_per_chunk;
   }

   void query_state::set_chunk_mode( const stream_options options )
   {
      check_current_transaction();
      const auto rows = checked_rows_per_chunk( options );
      check_pending_result( false );
      set_chunk_mode_impl( rows );
   }

   void query_state::set_chunk_mode_impl( const int rows )
   {
      const auto set_mode = [ & ] { return PQsetChunkedRowsMode( m_connection->underlying_raw_ptr(), rows ); };
      const auto result = connection_log( *m_connection ).call( &log::connection_t::set_chunk_mode, *m_connection, set_mode, rows );
      if( result == 0 ) {
         throw pq::error( "unable to switch to chunk mode" );
      }
      m_connection->m_streaming_mode = ( m_connection->pipeline_status() == pq::pipeline_status::off );
   }

   auto query_state::get_result() -> result
   {
      check_current_transaction();
      check_pending_result( true );
      const auto end = m_connection->operation_deadline();
      m_connection->check_deadline( end );
      return pq::result( read_query_result( std::move( m_connection->m_partial_result ), &end ) );
   }

   auto query_state::try_get_result() -> std::optional< result >
   {
      check_current_transaction();
      const recursion_guard guard( m_connection->m_nonblocking_read, "recursive nonblocking read" );
      check_pending_result( true );
      if( auto result = read_query_result( std::move( m_connection->m_partial_result ), nullptr ) ) {
         return pq::result( std::move( result ) );
      }
      return std::nullopt;
   }

   auto query_state::get_execute_result( const deadline end ) -> result
   {
      auto result = m_connection->require_first_result( end, "unable to obtain result" );
      return pq::result( read_query_result( std::move( result ), &end ) );
   }

   auto query_state::operation_deadline() const -> deadline
   {
      check_current_transaction();
      return m_connection->operation_deadline();
   }

   auto query_state::in_pipeline() const noexcept -> bool
   {
      return m_connection->pipeline_status() != pipeline_status::off;
   }

   auto query_state::read_query_result( native_result result, const deadline* end ) -> native_result
   {
      if( !m_connection->is_open() ) {
         m_connection->invalidate();
         throw pq::connection_error( "connection closed before reading result" );
      }
      if( !result ) {
         if( !m_connection->read_native_result( result, end ) ) {
            return result;
         }
         if( !result ) {
            throw pq::error( "unable to obtain result" );
         }
      }
      const auto status = PQresultStatus( result.get() );
      if( !end && ( ( status == PGRES_COPY_IN ) || ( status == PGRES_COPY_OUT ) || ( status == PGRES_COPY_BOTH ) ) ) {
         m_connection->invalidate();
         throw pq::error( "unexpected COPY response during nonblocking result retrieval, connection closed" );
      }
      switch( status ) {
         case PGRES_COPY_IN:
            result = m_connection->finish_copy( pq::connection::copy_end::abort, *end );
            break;

         case PGRES_COPY_OUT:
            std::ignore = m_connection->finish_copy( pq::connection::copy_end::cancel, *end );
            m_pending_result = false;
            throw pq::error( "unexpected COPY TO STDOUT, use table_reader" );

         // A sync marker has no trailing empty result.
         case PGRES_PIPELINE_SYNC:
            if( !m_connection->m_pipeline || ( m_connection->m_pipeline->next() != pq::connection::pipeline_state::next_result::sync_boundary ) ) {
               m_connection->invalidate();
               throw pq::connection_error( "unexpected pipeline synchronization marker" );
            }
            m_connection->m_pipeline->sync_consumed();
            return result;

         case PGRES_SINGLE_TUPLE:
         case PGRES_TUPLES_CHUNK:
            return result;

         default:
            if( !m_connection->complete_response( result, end ) ) {
               m_connection->m_partial_result = std::move( result );
               return {};
            }
      }

      // Construction can throw a SQL error even though the entire response was read.
      if( auto& pipeline = m_connection->m_pipeline ) {
         pipeline->command_completed();
      }
      m_pending_result = false;
      return result;
   }

   void query_state::consume_pipeline_sync()
   {
      check_order();
      m_connection->check_pipeline();
      const auto& pipeline = m_connection->m_pipeline;
      if( !pipeline->has_sync() ) {
         throw std::logic_error( "no pipeline synchronization marker pending" );
      }
      if( ( pipeline->next() != pq::connection::pipeline_state::next_result::sync_boundary ) || m_connection->m_partial_result ) {
         throw std::logic_error( "cannot consume synchronization marker with pending command results" );
      }

      const auto end = m_connection->operation_deadline();
      m_connection->check_deadline( end );
      const auto result = read_query_result( {}, &end );
      const auto status = PQresultStatus( result.get() );
      if( status == PGRES_FATAL_ERROR ) {
         throw_sqlstate( result.get() );
      }
      if( status != PGRES_PIPELINE_SYNC ) {
         throw pq::error( std::format( "unexpected result status: {}", PQresStatus( status ) ) );
      }
   }

}  // namespace tao::pq::internal
