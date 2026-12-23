// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_writer.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/result.hpp>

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
      std::ignore = m_transaction->connection()->start_copy( result_status::copy_in, end );
   }

   void table_writer::check_active() const
   {
      if( !m_transaction ) {
         throw std::logic_error( "COPY writer already finished" );
      }
      m_transaction->check_current_transaction();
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
      return pq::result( c->finish_copy( connection::copy_end::commit, c->operation_deadline() ).release() ).rows_affected();
   }

}  // namespace tao::pq
