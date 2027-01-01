// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_reader.hpp>

#include <cstddef>
#include <memory>
#include <string_view>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/copy_parser.hpp>
#include <tao/pq/internal/copy_reader_buffer.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/result_status.hpp>
#include <tao/pq/transaction.hpp>

namespace tao::pq
{
   table_reader::table_reader( const std::shared_ptr< transaction >& parent, const internal::statement statement )
      : m_transaction( transaction::acquire_copy_guard( parent ) )
   {
      const auto end = m_transaction->operation_deadline();
      m_transaction->send_impl( &end, statement );
      const auto& c = m_transaction->m_connection;
      {
         const auto result = c->start_copy( result_status::copy_out, end );
         m_columns = PQnfields( result.get() );
         m_binary = ( PQbinaryTuples( result.get() ) != 0 );
      }
      if( !m_binary ) {
         try {
            m_fields = std::make_unique_for_overwrite< const char*[] >( m_columns );
         }
         catch( ... ) {
            // COPY has started, but the reader destructor cannot run yet.
            c->invalidate();
            throw;
         }
      }
      m_busy = false;
   }

   table_reader::~table_reader()
   {
      m_busy = true;
      if( const auto guard = std::move( m_transaction ) ) {
         const auto& c = guard->m_connection;
         try {
            drain_impl( *c );
         }
         catch( ... ) {
            internal::log_dispatch( *c, &log::table_reader ).cleanup( *c, &log::table_reader_t::destructor_cleanup_failed, *this );
         }
      }
   }

   void table_reader::drain_impl( connection& c )
   {
      const auto result = c.finish_copy( connection::copy_end::drain, c.operation_deadline() );
      std::ignore = internal::check_copy_result( result.get() );
   }

   void table_reader::drain()
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      if( !m_transaction ) {
         return;
      }
      m_transaction->check_query_access();
      const auto guard = std::move( m_transaction );
      clear_buffer();
      drain_impl( *guard->m_connection );
   }

   void table_reader::cancel()
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      if( m_transaction ) {
         m_transaction->check_query_access();
      }
      if( const auto guard = std::move( m_transaction ) ) {
         clear_buffer();
         const auto& c = guard->m_connection;
         const auto result = c->finish_copy( connection::copy_end::cancel, c->operation_deadline() );
         try {
            std::ignore = internal::check_copy_result( result.get() );
         }
         catch( const pq::query_canceled& ) {
            // Accept query_canceled regardless of what caused it.
            return;
         }
      }
   }

   void table_reader::check_text_format() const
   {
      if( m_transaction ) {
         require_text();
      }
   }

   auto table_reader::get_raw_data() & -> std::string_view
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      return read_data();
   }

   auto table_reader::get_row() & -> bool
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      check_text_format();
      return get_row_impl();
   }

   auto table_reader::get_row_impl() -> bool
   {
      if( read_data().empty() ) {
         return false;
      }
      decode_row();
      return true;
   }

   auto table_reader::read_data() -> std::string_view
   {
      if( !m_transaction ) {
         return {};
      }
      m_transaction->check_query_access();
      clear_buffer();
      const auto& c = m_transaction->m_connection;
      const auto end = c->operation_deadline();
      m_buffer_size = c->get_copy_data( m_buffer, end );
      if( m_buffer_size > 0 ) {
         return { m_buffer.get(), m_buffer_size };
      }

      const auto guard = std::move( m_transaction );
      const auto result = c->finish_copy( connection::copy_end::read, end );
      std::ignore = internal::check_copy_result( result.get() );
      return {};
   }

   auto table_reader::parse_row() & -> bool
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      return parse_if_buffered();
   }

   auto internal::copy_reader_buffer::parse_if_buffered() -> bool
   {
      if( m_has_row ) {
         return true;
      }
      if( m_buffer_size == 0 ) {
         return false;
      }
      require_text();
      decode_row();
      return true;
   }

   void internal::copy_reader_buffer::decode_row()
   {
      try {
         internal::parse_copy_row( { m_buffer.get(), m_buffer_size }, { m_fields.get(), m_columns } );
      }
      catch( ... ) {
         // Decoding may already have modified the row. Never parse it a second time.
         clear_buffer();
         throw;
      }
      m_has_row = true;
   }

}  // namespace tao::pq
