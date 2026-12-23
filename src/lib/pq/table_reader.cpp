// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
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
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/result_status.hpp>

namespace tao::pq
{
   table_reader::~table_reader()
   {
      m_busy = true;
      if( const auto guard = std::move( m_transaction ) ) {
         const auto& c = guard->connection();
         try {
            const auto result = c->finish_copy( connection::copy_end::drain, c->operation_deadline() );
            std::ignore = internal::check_copy_result( result.get() );
         }
         catch( ... ) {
            internal::log_dispatch( c->log_handler(), &log::table_reader ).cleanup( *c, &log::table_reader_t::destructor_cleanup_failed, *this );
         }
      }
   }

   void table_reader::cancel()
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      if( m_transaction ) {
         m_transaction->check_current_transaction();
      }
      if( const auto guard = std::move( m_transaction ) ) {
         m_has_row = false;
         m_buffer_size = 0;
         m_buffer.reset();
         const auto& c = guard->connection();
         const auto result = c->finish_copy( connection::copy_end::cancel, c->operation_deadline() );
         try {
            std::ignore = internal::check_copy_result( result.get() );
         }
         catch( const pq::query_canceled& ) {
            // Cancellation reached the server before COPY completed.
            return;
         }
      }
   }

   void table_reader::check_result( const internal::deadline end )
   {
      const auto& c = m_transaction->connection();
      const auto result = c->start_copy( result_status::copy_out, end );
      m_columns = PQnfields( result.get() );
      m_binary = PQbinaryTuples( result.get() ) != 0;
      if( m_binary ) {
         return;
      }
      try {
         m_fields = std::make_unique_for_overwrite< const char*[] >( m_columns );
      }
      catch( ... ) {
         // COPY has started, but the reader destructor cannot run yet.
         c->invalidate();
         throw;
      }
   }

   void table_reader::check_text_format() const
   {
      if( m_binary && m_transaction ) {
         throw std::logic_error( "typed COPY reading requires text format" );
      }
   }

   auto table_reader::get_raw_data() & -> std::string_view
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      return read_data();
   }

   auto table_reader::get_row() -> bool
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      return get_row_impl();
   }

   auto table_reader::get_row_impl() -> bool
   {
      check_text_format();
      if( read_data().empty() ) {
         return false;
      }
      parse_buffer();
      return true;
   }

   auto table_reader::read_data() -> std::string_view
   {
      if( m_transaction ) {
         m_transaction->check_current_transaction();
      }
      m_has_row = false;
      m_buffer_size = 0;
      if( !m_transaction ) {
         m_buffer.reset();
         return {};
      }
      const auto end = m_transaction->connection()->operation_deadline();
      m_buffer_size = m_transaction->connection()->get_copy_data( m_buffer, end );
      if( m_buffer_size > 0 ) {
         return { m_buffer.get(), m_buffer_size };
      }

      const auto guard = std::move( m_transaction );
      const auto& c = guard->connection();
      const auto result = c->finish_copy( connection::copy_end::read, end );
      std::ignore = internal::check_copy_result( result.get() );
      return {};
   }

   auto table_reader::parse_row() -> bool
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
      if( m_has_row ) {
         return true;
      }
      if( m_buffer_size == 0 ) {
         return false;
      }
      check_text_format();
      parse_buffer();
      return true;
   }

   void internal::copy_reader_buffer::parse_buffer()
   {
      try {
         internal::parse_copy_row( { m_buffer.get(), m_buffer_size }, { m_fields.get(), m_columns } );
      }
      catch( ... ) {
         // Decoding may already have modified the row. Never parse it a second time.
         m_buffer_size = 0;
         m_buffer.reset();
         throw;
      }
      m_has_row = true;
   }

}  // namespace tao::pq
