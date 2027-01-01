// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection_attempt.hpp>

#include <chrono>
#include <memory>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/poll.hpp>

namespace tao::pq
{
   connection_attempt::connection_attempt( PGconn* pgconn, const std::chrono::steady_clock::time_point created_at )
      : m_pgconn( pgconn, &PQfinish ),
        m_created_at( created_at )
   {
      if( !pgconn || ( PQstatus( pgconn ) == CONNECTION_BAD ) ) {
         throw connection_error( PQerrorMessage( pgconn ) );
      }
   }

   void connection_attempt::check_active() const
   {
      if( !m_pgconn ) {
         throw std::logic_error( "inactive connection attempt" );
      }
   }

   auto connection_attempt::interest() const -> socket_interest
   {
      check_active();
      const auto fd = PQsocket( m_pgconn.get() );
      if( fd < 0 ) {
         throw connection_error( "PQsocket(): unable to retrieve file descriptor" );
      }
      return { fd, !m_write, m_write };
   }

   auto connection_attempt::poll_native() -> std::unique_ptr< PGconn, decltype( &PQfinish ) >
   {
      check_active();
      // libpq requires a writable socket before the first native poll.
      if( std::exchange( m_first, false ) ) {
         return { nullptr, &PQfinish };
      }
      // Restore ownership only for a pending poll so exceptions leave the attempt inactive.
      auto pgconn = std::move( m_pgconn );
      switch( PQconnectPoll( pgconn.get() ) ) {
         case PGRES_POLLING_READING:
            m_write = false;
            break;
         case PGRES_POLLING_WRITING:
            m_write = true;
            break;
         case PGRES_POLLING_OK:
            return pgconn;
         case PGRES_POLLING_FAILED:
            throw connection_error( PQerrorMessage( pgconn.get() ) );
         default:
            throw connection_error( "unexpected PQconnectPoll() status" );
      }
      m_pgconn = std::move( pgconn );
      return { nullptr, &PQfinish };
   }

   void internal::check_connect_deadline( const std::chrono::steady_clock::time_point deadline )
   {
      if( std::chrono::steady_clock::now() >= deadline ) {
         throw timeout_reached( "connection establishment deadline expired" );
      }
   }

   auto connection_attempt::finish_native( const std::chrono::steady_clock::time_point deadline ) -> std::unique_ptr< PGconn, decltype( &PQfinish ) >
   {
      while( true ) {
         internal::check_connect_deadline( deadline );
         if( auto pgconn = poll_native() ) {
            internal::check_connect_deadline( deadline );
            return pgconn;
         }
         const auto events = interest();
         while( true ) {
            const auto interval = internal::remaining_poll_interval( std::chrono::steady_clock::now(), deadline );
            if( interval.milliseconds == 0 ) {
               throw timeout_reached( "connection establishment deadline expired" );
            }
            const auto status = internal::poll_connect( events, interval.milliseconds );
            if( ( status == poll::status::timeout ) && !interval.capped ) {
               throw timeout_reached( "connection establishment deadline expired" );
            }
            if( ( status == poll::status::readable ) || ( status == poll::status::writable ) ) {
               break;
            }
         }
      }
   }

   auto connection_attempt::poll() & -> std::shared_ptr< connection >
   {
      if( auto pgconn = poll_native() ) {
         return std::make_shared< connection >( connection::private_key(), std::move( pgconn ), m_created_at );
      }
      return nullptr;
   }

}  // namespace tao::pq
