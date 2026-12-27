// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_CONNECTION_RECEIVE_HPP
#define TAO_PQ_INTERNAL_CONNECTION_RECEIVE_HPP

#include <cstdio>
#include <exception>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/log.hpp>
#include <tao/pq/notice.hpp>

namespace tao::pq
{
   namespace internal
   {
      // PGresults inherit libpq's callback and argument, even when copied or
      // retained past a pool checkout. Never put a borrowed pointer in either.
      // Only the synchronous libpq call has access to this thread's buffer.
      class notice_capture final
      {
         static inline thread_local notice_capture* active = nullptr;

         PGconn* const m_conn;
         const PQnoticeReceiver m_previous;
         notice_capture* const m_outer;
         std::vector< notice >& m_pending;
         std::exception_ptr& m_failure;

         static void capture( void*, const PGresult* result ) noexcept
         {
            if( !active ) {
               // A native result operation outside the original libpq call.
               std::fputs( PQresultErrorMessage( result ), stderr );
               return;
            }
            try {
               notice n;
               n.message = PQresultErrorMessage( result );
               if( const auto* state = PQresultErrorField( result, PG_DIAG_SQLSTATE ) ) {
                  n.sqlstate = state;
               }
               n.diagnostics = internal::extract_diagnostics( result );
               active->m_pending.push_back( std::move( n ) );
            }
            catch( ... ) {
               if( !active->m_failure ) {
                  active->m_failure = std::current_exception();
               }
            }
         }

      public:
         notice_capture( PGconn* conn, std::vector< notice >& pending, std::exception_ptr& failure ) noexcept
            : m_conn( conn ),
              m_previous( PQsetNoticeReceiver( conn, capture, nullptr ) ),
              m_outer( std::exchange( active, this ) ),
              m_pending( pending ),
              m_failure( failure )
         {}

         ~notice_capture()
         {
            active = m_outer;
            PQsetNoticeReceiver( m_conn, m_previous, nullptr );
         }

         notice_capture( const notice_capture& ) = delete;
         notice_capture( notice_capture&& ) = delete;
         void operator=( const notice_capture& ) = delete;
         void operator=( notice_capture&& ) = delete;
      };
   }  // namespace internal

   template< typename F >
   auto connection::receive( F read ) const
   {
      if( !m_pgconn || ( !m_notice_handler && !( m_log && m_log->connection.notice ) ) ) {
         return read();
      }
      // A raw receiver has its own opaque argument which libpq cannot return.
      if( PQsetNoticeReceiver( m_pgconn.get(), nullptr, nullptr ) != m_default_receiver ) {
         return read();
      }
      std::vector< notice > pending;
      // Some reads return a unique_ptr, which must be movable on return.
      auto result = [ & ] {  // NOLINT(misc-const-correctness)
         const internal::notice_capture capture( m_pgconn.get(), pending, m_notice_exception );
         return read();
      }();
      if( !pending.empty() ) {
         dispatch_notices( pending );
         if( !m_pgconn ) {
            throw pq::connection_error( "connection closed during notice delivery" );
         }
      }
      return result;
   }
}  // namespace tao::pq

#endif
