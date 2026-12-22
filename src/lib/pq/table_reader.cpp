// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_reader.hpp>

#include <cassert>
#include <cstddef>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/result.hpp>

namespace tao::pq
{
   table_reader::~table_reader()
   {
      if( m_transaction ) {
         const auto& c = m_transaction->connection();
         try {
            auto result = c->finish_copy( connection::copy_end::drain, c->timeout_end() );
            if( PQresultStatus( result.get() ) == PGRES_FATAL_ERROR ) {
               internal::throw_sqlstate( std::move( result ) );
            }
         }
         catch( ... ) {
            internal::log_dispatch( c->log_handler(), &log::table_reader ).invoke( &log::table_reader_t::destructor_cleanup_failed, *this );
         }
      }
   }

   void table_reader::cancel()
   {
      if( const auto guard = std::move( m_transaction ) ) {
         m_has_data = false;
         m_buffer.reset();
         const auto& c = guard->connection();
         auto result = c->finish_copy( connection::copy_end::cancel, c->timeout_end() );
         try {
            std::ignore = pq::result( result.release() );
         }
         catch( const pq::query_canceled& ) {
            // Cancellation reached the server before COPY completed.
            return;
         }
      }
   }

   void table_reader::check_result()
   {
      const auto& c = m_transaction->connection();
      m_columns = c->start_copy( result_status::copy_out );
      try {
         m_data = std::make_unique_for_overwrite< const char*[] >( m_columns );
      }
      catch( ... ) {
         // COPY has started, but the reader destructor cannot run yet.
         c->invalidate();
         throw;
      }
   }

   auto table_reader::get_raw_data() -> std::string_view
   {
      m_has_data = false;
      if( !m_transaction ) {
         m_buffer.reset();
         return {};
      }
      const auto size = m_transaction->connection()->get_copy_data( m_buffer );
      if( size > 0 ) {
         return { m_buffer.get(), size };
      }

      const auto guard = std::move( m_transaction );
      const auto& c = guard->connection();
      std::ignore = pq::result( c->finish_copy( connection::copy_end::read, c->timeout_end() ).release() );
      return {};
   }

   auto table_reader::parse_data() noexcept -> bool
   {
      // Parsing modifies the buffer in place. Only a new read clears the fields.
      if( has_data() ) {
         return true;
      }
      char* read = m_buffer.get();
      if( read == nullptr ) {
         return false;
      }
      if( m_columns == 0 ) {
         // PostgreSQL sends a bare newline for each zero-column row.
         m_has_data = true;
         return true;
      }
      std::size_t column = 0;
      char* write = read;
      const char* begin = write;
      while( auto* pos = std::strpbrk( read, "\t\\\n" ) ) {
         if( write == read ) {
            write = pos;
         }
         else if( const auto prefix_size = pos - read ) {
            std::memmove( write, read, prefix_size );
            write += prefix_size;
         }
         if( *pos == '\\' && pos[ 1 ] == 'N' ) {
            assert( write == begin );
            begin = nullptr;
            pos += 2;
         }
         switch( *pos ) {
            case '\t':
               if( column + 1 >= m_columns ) {
                  return false;
               }
               m_data[ column++ ] = begin;
               *write = '\0';
               begin = write = read = ++pos;
               break;

            case '\\':
               read = pos + 1;
               switch( *read++ ) {
                  case 'b':
                     *write++ = '\b';
                     break;

                  case 'f':
                     *write++ = '\f';
                     break;

                  case 'n':
                     *write++ = '\n';
                     break;

                  case 'r':
                     *write++ = '\r';
                     break;

                  case 't':
                     *write++ = '\t';
                     break;

                  case 'v':
                     *write++ = '\v';
                     break;

                  case '\\':
                     *write++ = '\\';
                     break;

                  default:                // LCOV_EXCL_LINE
                     std::unreachable();  // LCOV_EXCL_LINE
               }
               break;

            case '\n':
               if( column + 1 != m_columns ) {
                  return false;
               }
               m_data[ column ] = begin;
               *write = '\0';
               m_has_data = true;
               return true;

            default:                // LCOV_EXCL_LINE
               std::unreachable();  // LCOV_EXCL_LINE
         }
      }
      std::unreachable();  // LCOV_EXCL_LINE
   }

}  // namespace tao::pq
