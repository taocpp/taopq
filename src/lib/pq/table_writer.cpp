// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_writer.hpp>

#include <chrono>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/log.hpp>
#include <tao/pq/result.hpp>

namespace tao::pq
{
   table_writer::~table_writer()
   {
      if( m_transaction ) {
         const auto& c = m_transaction->connection();
         try {
            std::ignore = c->finish_copy( connection::copy_end::abort, c->timeout_end() );
         }
         catch( ... ) {
            if( const auto log = c->log_handler() ) {
               internal::invoke_log( log->table_writer.destructor_cleanup_failed, *this );
            }
         }
      }
   }

   void table_writer::check_result()
   {
      const auto end = m_transaction->connection()->timeout_end();
      const auto result = m_transaction->connection()->get_result( end );
      switch( PQresultStatus( result.get() ) ) {
         case PGRES_COPY_IN:
            break;

         case PGRES_COPY_OUT:
            std::ignore = m_transaction->connection()->finish_copy( connection::copy_end::cancel, end );
            throw std::runtime_error( "unexpected COPY TO statement" );

         case PGRES_COMMAND_OK:
         case PGRES_TUPLES_OK:
            m_transaction->connection()->consume_empty_result( end );
            throw std::runtime_error( "expected COPY FROM statement" );

         case PGRES_EMPTY_QUERY:
            m_transaction->connection()->consume_empty_result( end );
            throw std::runtime_error( "unexpected empty query" );

         default:
            m_transaction->connection()->consume_empty_result( end );
            internal::throw_sqlstate( result.get() );
      }
   }

   void table_writer::insert_raw( const std::string_view data )
   {
      if( !m_transaction ) {
         throw std::logic_error( "COPY writer already finished" );
      }
      m_transaction->connection()->put_copy_data( data.data(), data.size() );
   }

   auto table_writer::commit() -> std::size_t
   {
      const auto guard = std::move( m_transaction );
      if( !guard ) {
         throw std::logic_error( "COPY writer already finished" );
      }
      const auto& c = guard->connection();
      return pq::result( c->finish_copy( connection::copy_end::commit, c->timeout_end() ).release() ).rows_affected();
   }

}  // namespace tao::pq
