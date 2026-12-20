// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/transaction_base.hpp>

#include <chrono>
#include <cstdio>
#include <format>
#include <memory>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/result.hpp>

namespace tao::pq
{
   transaction_base::transaction_base( const std::shared_ptr< pq::connection >& connection ) noexcept  // NOLINT(modernize-pass-by-value)
      : m_connection( connection )
   {}

   auto transaction_base::current_transaction() const noexcept -> transaction_base*&
   {
      return m_connection->m_current_transaction;
   }

   void transaction_base::check_current_transaction() const
   {
      if( !m_connection || this != current_transaction() ) {
         throw std::logic_error( "invalid transaction order" );
      }
   }

   void transaction_base::send_params( const char* statement,
                                       const int n_params,
                                       const Oid types[],
                                       const char* const values[],
                                       const int lengths[],
                                       const int formats[] )
   {
      check_current_transaction();
      m_connection->send_params( statement, n_params, types, values, lengths, formats );
   }

   void transaction_base::set_single_row_mode()
   {
      check_current_transaction();
      const auto set_mode = [ & ] { return PQsetSingleRowMode( m_connection->underlying_raw_ptr() ); };
      const auto result = internal::connection_log( m_connection->log_handler() ).call( &log::connection_t::set_single_row_mode, *m_connection, set_mode );
      if( result == 0 ) {
         throw std::runtime_error( "unable to switch to single row mode" );
      }
      m_connection->m_streaming_mode = m_connection->pipeline_status() == pq::pipeline_status::off;
   }

#if defined( LIBPQ_HAS_CHUNK_MODE )
   void transaction_base::set_chunk_mode( const int rows )
   {
      check_current_transaction();
      const auto set_mode = [ & ] { return PQsetChunkedRowsMode( m_connection->underlying_raw_ptr(), rows ); };
      const auto result = internal::connection_log( m_connection->log_handler() ).call( &log::connection_t::set_chunk_mode, *m_connection, set_mode, rows );
      if( result == 0 ) {
         throw std::runtime_error( "unable to switch to chunk mode" );
      }
      m_connection->m_streaming_mode = m_connection->pipeline_status() == pq::pipeline_status::off;
   }
#endif

   auto transaction_base::get_result( const std::chrono::steady_clock::time_point start ) -> result
   {
      check_current_transaction();
      const auto end = m_connection->timeout_end( start );

      auto result = m_connection->get_result( end );
      if( !result ) {
         throw std::runtime_error( "unable to obtain result" );
      }

      switch( PQresultStatus( result.get() ) ) {
         case PGRES_COPY_IN:
            return pq::result( m_connection->finish_copy( pq::connection::copy_end::abort, end ).release() );

         case PGRES_COPY_OUT:
            std::ignore = m_connection->finish_copy( pq::connection::copy_end::cancel, end );
            throw std::runtime_error( "unexpected COPY TO statement" );

         // A sync marker has no trailing empty result.
         case PGRES_PIPELINE_SYNC:
         case PGRES_SINGLE_TUPLE:
#if defined( LIBPQ_HAS_CHUNK_MODE )
         case PGRES_TUPLES_CHUNK:
#endif
            return pq::result( result.release() );

         default:;
      }

      m_connection->consume_empty_result( end );
      return pq::result( result.release() );
   }

   void transaction_base::consume_pipeline_sync( const std::chrono::steady_clock::time_point start )
   {
      check_current_transaction();
      const auto end = m_connection->timeout_end( start );

      const auto result = m_connection->get_result( end );
      if( !result ) {
         throw std::runtime_error( "unable to obtain result" );
      }

      const auto status = PQresultStatus( result.get() );
      if( status != PGRES_PIPELINE_SYNC ) {
         throw std::runtime_error( std::format( "unexpected result status: {}", PQresStatus( status ) ) );
      }
   }

}  // namespace tao::pq
