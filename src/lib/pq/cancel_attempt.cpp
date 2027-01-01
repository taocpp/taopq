// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/cancel_attempt.hpp>

#include <memory>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>

namespace tao::pq
{
   cancel_attempt::cancel_attempt( std::shared_ptr< connection > checkout, std::unique_ptr< PGcancelConn, decltype( &PQcancelFinish ) > cancel ) noexcept
      : m_checkout( std::move( checkout ) ),
        m_cancel( std::move( cancel ) )
   {}

   auto cancel_attempt::operator=( cancel_attempt&& other ) noexcept -> cancel_attempt&
   {
      // Return the previous checkout only after replacing the entire attempt.
      m_cancel = std::move( other.m_cancel );
      m_first = other.m_first;
      m_write = other.m_write;
      m_checkout = std::move( other.m_checkout );
      return *this;
   }

   void cancel_attempt::check_active() const
   {
      if( !m_cancel ) {
         throw std::logic_error( "inactive cancellation attempt" );
      }
   }

   auto cancel_attempt::interest() const -> socket_interest
   {
      check_active();
      const auto fd = PQcancelSocket( m_cancel.get() );
      if( fd < 0 ) {
         throw pq::error( "PQcancelSocket(): unable to retrieve file descriptor" );
      }
      return { fd, !m_write, m_write };
   }

   auto cancel_attempt::poll() & -> bool
   {
      check_active();
      // libpq requires a writable socket before the first native poll.
      if( std::exchange( m_first, false ) ) {
         return false;
      }
      const auto status = PQcancelPoll( m_cancel.get() );
      if( ( status == PGRES_POLLING_READING ) || ( status == PGRES_POLLING_WRITING ) ) {
         m_write = ( status == PGRES_POLLING_WRITING );
         return false;
      }
      // Consume the attempt even on failure, keeping the handle alive for PQcancelErrorMessage().
      const auto finished = std::move( *this );
      if( status == PGRES_POLLING_FAILED ) {
         throw pq::error( internal::libpq_error_message( "PQcancelPoll()", PQcancelErrorMessage( finished.m_cancel.get() ) ) );
      }
      if( status != PGRES_POLLING_OK ) {
         throw pq::error( "unexpected PQcancelPoll() status" );
      }
      return true;
   }

}  // namespace tao::pq
