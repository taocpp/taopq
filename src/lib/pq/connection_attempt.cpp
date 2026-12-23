// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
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

namespace tao::pq
{
   connection_attempt::connection_attempt( PGconn* pgconn, const std::chrono::steady_clock::time_point created_at )
      : m_pgconn( pgconn, &PQfinish ),
        m_created_at( created_at )
   {
      if( !pgconn || PQstatus( pgconn ) == CONNECTION_BAD ) {
         throw connection_error( PQerrorMessage( pgconn ) );
      }
   }

   void connection_attempt::check_active() const
   {
      if( !m_pgconn ) {
         throw std::logic_error( "inactive connection attempt" );
      }
   }

   auto connection_attempt::socket() const -> int
   {
      check_active();
      const auto fd = PQsocket( m_pgconn.get() );
      if( fd < 0 ) {
         throw connection_error( "PQsocket(): unable to retrieve file descriptor" );
      }
      return fd;
   }

   auto connection_attempt::wait_for_write() const -> bool
   {
      check_active();
      return m_wait_for_write;
   }

   auto connection_attempt::poll_native() -> std::unique_ptr< PGconn, decltype( &PQfinish ) >
   {
      check_active();
      auto pgconn = std::move( m_pgconn );
      switch( PQconnectPoll( pgconn.get() ) ) {
         case PGRES_POLLING_READING:
            m_wait_for_write = false;
            break;
         case PGRES_POLLING_WRITING:
            m_wait_for_write = true;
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

   auto connection_attempt::poll() -> std::shared_ptr< connection >
   {
      if( auto pgconn = poll_native() ) {
         return std::make_shared< connection >( connection::private_key(), std::move( pgconn ), m_created_at );
      }
      return nullptr;
   }

}  // namespace tao::pq
