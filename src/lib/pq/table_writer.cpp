// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_writer.hpp>

#include <charconv>
#include <cstddef>
#include <format>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/result_status.hpp>

namespace tao::pq
{
   table_writer::~table_writer()
   {
      m_busy = true;
      if( m_transaction ) {
         abort_copy( m_transaction->connection()->operation_deadline() );
      }
   }

   void table_writer::abort_copy( const internal::deadline end ) noexcept
   {
      const auto guard = std::move( m_transaction );
      const auto& c = guard->connection();
      try {
         std::ignore = c->finish_copy( connection::copy_end::abort, end );
      }
      catch( ... ) {
         internal::log_dispatch( c->log_handler(), &log::table_writer ).invoke( &log::table_writer_t::destructor_cleanup_failed, *this );
      }
   }

   void table_writer::check_result( const internal::deadline end )
   {
      const auto result = m_transaction->connection()->start_copy( result_status::copy_in, end );
      m_columns = PQnfields( result.get() );
      m_binary = PQbinaryTuples( result.get() ) != 0;
   }

   void table_writer::check_active() const
   {
      if( !m_transaction ) {
         throw std::logic_error( "COPY writer already finished" );
      }
      m_transaction->check_current_transaction();
   }

   void table_writer::check_insert( const std::size_t columns ) const
   {
      check_active();
      if( m_binary ) {
         throw std::logic_error( "typed COPY writing requires text format" );
      }
      if( columns != m_columns ) {
         throw std::invalid_argument( std::format( "COPY expected {} columns, got {}", m_columns, columns ) );
      }
   }

   void table_writer::insert_raw( const std::string_view data )
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
      check_active();
      write_data( data );
   }

   void table_writer::write_data( const std::string_view data )
   {
      const auto& c = m_transaction->connection();
      const auto end = c->operation_deadline();
      try {
         c->put_copy_data( data, end );
      }
      catch( ... ) {
         // Earlier chunks may already have been accepted. Never commit a partial write.
         abort_copy( end );
         throw;
      }
   }

   auto table_writer::commit() -> std::size_t
   {
      const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
      check_active();
      const auto guard = std::move( m_transaction );
      const auto& c = guard->connection();
      const auto result = c->finish_copy( connection::copy_end::commit, c->operation_deadline() );
      if( PQresultStatus( result.get() ) == PGRES_FATAL_ERROR ) {
         internal::throw_sqlstate( result.get() );
      }
      constexpr std::string_view prefix = "COPY ";
      const std::string_view tag = PQcmdStatus( result.get() );
      if( tag.starts_with( prefix ) ) {
         std::size_t count;
         const auto* const end = tag.data() + tag.size();
         const auto [ ptr, ec ] = std::from_chars( tag.data() + prefix.size(), end, count );
         if( ec == std::errc() && ptr == end ) {
            return count;
         }
      }
      throw result_error( "unexpected COPY command tag" );
   }

}  // namespace tao::pq
