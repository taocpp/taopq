// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_writer.hpp>

#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/copy_parser.hpp>
#include <tao/pq/internal/copy_writer_buffer.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/result_status.hpp>
#include <tao/pq/transaction.hpp>

namespace tao::pq
{
   table_writer::table_writer( const std::shared_ptr< transaction >& parent, const internal::statement statement )
      : m_transaction( transaction::acquire_copy_guard( parent ) )
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
      const auto end = m_transaction->operation_deadline();
      m_transaction->send_impl( &end, statement );
      const auto result = m_transaction->m_connection->start_copy( result_status::copy_in, end );
      m_columns = PQnfields( result.get() );
      m_binary = ( PQbinaryTuples( result.get() ) != 0 );
   }

   table_writer::~table_writer()
   {
      m_busy = true;
      if( m_transaction ) {
         abort_noexcept( m_transaction->m_connection->operation_deadline() );
      }
   }

   void table_writer::abort()
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
      if( m_transaction ) {
         m_transaction->check_query_access();
         abort_copy( m_transaction->m_connection->operation_deadline() );
      }
   }

   void table_writer::abort_copy( const internal::deadline end )
   {
      const auto guard = std::move( m_transaction );
      std::string().swap( m_buffer );
      const auto result = guard->m_connection->finish_copy( connection::copy_end::abort, end );
      internal::check_copy_abort( result.get() );
   }

   void internal::check_copy_abort( const PGresult* result )
   {
      if( PQresultStatus( result ) != PGRES_FATAL_ERROR ) {
         throw result_error( "unexpected successful COPY response after abort" );
      }
      const auto* state = PQresultErrorField( result, PG_DIAG_SQLSTATE );
      // CopyFail, independent cancellation and statement_timeout can all produce
      // query_canceled. The SQLSTATE cannot identify the cause.
      if( !state || ( std::string_view( state ) != "57014" ) ) {
         internal::throw_sqlstate( result );
      }
   }

   void table_writer::abort_noexcept( const internal::deadline end ) noexcept
   {
      // Keep the transaction guard alive through any cleanup callback.
      const auto guard = m_transaction;
      try {
         abort_copy( end );
      }
      catch( ... ) {
         const auto& c = *guard->m_connection;
         internal::log_dispatch( c, &log::table_writer ).cleanup( c, &log::table_writer_t::destructor_cleanup_failed, *this );
      }
   }

   void table_writer::check_active() const
   {
      if( !m_transaction ) {
         throw std::logic_error( "COPY writer already finished" );
      }
      m_transaction->check_query_access();
   }

   void internal::check_copy_insert( const bool is_binary, const std::size_t expected, const std::optional< std::size_t > columns )
   {
      if( !columns ) {
         return;
      }
      if( is_binary ) {
         throw std::logic_error( "cannot insert typed rows into binary COPY, use insert_raw()" );
      }
      if( *columns != expected ) {
         throw std::invalid_argument( std::format( "COPY expected {} columns, got {}", expected, *columns ) );
      }
   }

   auto table_writer::insert_deadline( const std::optional< std::size_t > columns ) const -> internal::deadline
   {
      check_active();
      internal::check_copy_insert( m_binary, m_columns, columns );
      return m_transaction->m_connection->operation_deadline();
   }

   void table_writer::insert_raw( const binary_view data ) &
   {
      insert_raw( internal::copy_input_view( data ) );
   }

   void table_writer::write_data( const std::string_view data, const internal::deadline end )
   {
      const auto& c = m_transaction->m_connection;
      try {
         c->put_copy_data( data, m_queued, end );
      }
      catch( ... ) {
         // Earlier chunks may already have been accepted. Never finish a partial write.
         abort_noexcept( end );
         throw;
      }
   }

   auto table_writer::finish() -> std::size_t
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
      check_active();
      const auto guard = std::move( m_transaction );
      std::string().swap( m_buffer );
      const auto& c = guard->m_connection;
      const auto result = c->finish_copy( connection::copy_end::finish, c->operation_deadline() );
      return internal::check_copy_result( result.get() );
   }

}  // namespace tao::pq
