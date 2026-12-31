// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/cancel_handle.hpp>

#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/cancel_attempt.hpp>
#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/log.hpp>

namespace tao::pq
{
   cancel_handle::cancel_handle( connection& c )
      : m_connection( c.weak_from_this() ),
        m_cancel( PQcancelCreate( c.underlying_raw_ptr() ), &PQcancelFinish )
   {
      if( !m_cancel ) {
         throw pq::error( "unable to allocate cancellation connection" );
      }
      if( PQcancelStatus( m_cancel.get() ) == CONNECTION_BAD ) {
         throw pq::error( internal::libpq_error_message( "PQcancelCreate()", PQcancelErrorMessage( m_cancel.get() ) ) );
      }
   }

   auto cancel_handle::consume() -> cancel_attempt
   {
      // Consume even on failure. Pin this checkout without accessing its PGconn.
      auto request = std::move( m_cancel );
      if( !request ) {
         throw std::logic_error( "empty cancellation handle" );
      }
      auto checkout = m_connection.lock();
      if( !checkout ) {
         throw std::logic_error( "expired cancellation handle" );
      }
      return cancel_attempt( std::move( checkout ), std::move( request ) );
   }

   void cancel_handle::dispatch( const connection* log_source )
   {
      const auto request = consume();
      const auto send = [ & ] { return PQcancelBlocking( request.m_cancel.get() ); };
      // Only synchronous COPY cleanup may access the connection's logger.
      const auto result = log_source ? internal::connection_log( *log_source ).call( &log::connection_t::cancel, *log_source, send ) : send();
      if( result == 0 ) {
         throw pq::error( internal::libpq_error_message( "PQcancelBlocking()", PQcancelErrorMessage( request.m_cancel.get() ) ) );
      }
   }

   void cancel_handle::cancel()
   {
      dispatch( nullptr );
   }

   auto cancel_handle::cancel_start() -> cancel_attempt
   {
      auto attempt = consume();
      if( PQcancelStart( attempt.m_cancel.get() ) == 0 ) {
         throw pq::error( internal::libpq_error_message( "PQcancelStart()", PQcancelErrorMessage( attempt.m_cancel.get() ) ) );
      }
      return attempt;
   }

   auto connection::make_cancel_handle() -> cancel_handle
   {
      check_protocol_access();
      return make_cancel_handle_impl();
   }

   auto connection::make_cancel_handle_impl() -> cancel_handle
   {
      if( m_dispatching ) {
         throw std::logic_error( "cannot create a cancellation handle during a callback" );
      }
      if( !is_open() ) {
         throw connection_error( "cannot create a cancellation handle on a closed connection" );
      }
      return cancel_handle( *this );
   }

   void connection::cancel()
   {
      make_cancel_handle().dispatch( this );
   }

}  // namespace tao::pq
