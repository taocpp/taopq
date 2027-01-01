// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/query_attempt.hpp>

#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/transaction.hpp>

#include "internal/exclusive_operation.hpp"

namespace tao::pq
{
   struct query_attempt::operation
   {
      internal::exclusive_operation access;
      std::shared_ptr< transaction > tr;
      bool write = true;

      explicit operation( std::shared_ptr< transaction > owner ) noexcept
         : tr( std::move( owner ) )
      {}

      ~operation()
      {
         if( access.active() ) {
            access.get().invalidate();
            release();
         }
      }

      operation( const operation& ) = delete;
      operation( operation&& ) = delete;
      void operator=( const operation& ) = delete;
      void operator=( operation&& ) = delete;

      void release() noexcept
      {
         const auto cleanup = access.release();
         tr.reset();
      }
   };

   query_attempt::query_attempt( std::shared_ptr< transaction > tr )
      : m_operation( std::make_unique< operation >( std::move( tr ) ) )
   {}

   query_attempt::query_attempt( query_attempt&& ) noexcept = default;

   auto query_attempt::operator=( query_attempt&& ) noexcept -> query_attempt& = default;

   query_attempt::~query_attempt() = default;

   void query_attempt::acquire() noexcept
   {
      m_operation->access.acquire( m_operation->tr->connection(), connection::exclusive_operation_kind::query );
   }

   auto query_attempt::active() const -> operation&
   {
      if( !m_operation || !m_operation->access.active() ) {
         throw std::logic_error( "inactive query attempt" );
      }
      return *m_operation;
   }

   auto query_attempt::make_cancel_handle() const -> cancel_handle
   {
      return active().access.get().make_cancel_handle_impl();
   }

   auto query_attempt::interest() const -> socket_interest
   {
      const auto& op = active();
      return { op.access.get().socket(), true, op.write };
   }

   auto query_attempt::poll() & -> std::optional< result >
   {
      auto& op = active();
      const auto guard = op.access.guard_poll( "query poll during callback", "recursive query poll" );
      auto& c = op.access.get();
      internal::native_result response;
      try {
         if( op.write ) {
            op.write = !c.try_flush_impl();
         }
         // Check buffered input first, then make at most one nonblocking read.
         response = op.tr->read_query_result( std::move( c.m_partial_result ), nullptr );
         if( !response ) {
            c.consume_input_impl();
            response = op.tr->read_query_result( std::move( c.m_partial_result ), nullptr );
            if( !response ) {
               return std::nullopt;
            }
         }
         // Only stream_start() enables chunks. Keep ownership until the terminal response.
         if( PQresultStatus( response.get() ) == PGRES_TUPLES_CHUNK ) {
            return result( std::move( response ) );
         }
      }
      catch( ... ) {
         m_operation.reset();
         throw;
      }

      // A complete response can still report a SQL error during construction.
      op.release();
      m_operation.reset();
      return result( std::move( response ) );
   }
}  // namespace tao::pq
