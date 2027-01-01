// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CONNECTION_ATTEMPT_HPP
#define TAO_PQ_CONNECTION_ATTEMPT_HPP

#include <chrono>
#include <memory>

#include <libpq-fe.h>

#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   class connection;

   class connection_attempt final
   {
      friend class connection;
      friend class connection_pool;

      std::unique_ptr< PGconn, decltype( &PQfinish ) > m_pgconn;
      std::chrono::steady_clock::time_point m_created_at;
      bool m_first = true;
      bool m_write = true;

      connection_attempt( PGconn* pgconn, std::chrono::steady_clock::time_point created_at );
      void check_active() const;
      [[nodiscard]] auto finish_native( std::chrono::steady_clock::time_point deadline ) -> std::unique_ptr< PGconn, decltype( &PQfinish ) >;
      [[nodiscard]] auto poll_native() -> std::unique_ptr< PGconn, decltype( &PQfinish ) >;

   public:
      connection_attempt( const connection_attempt& ) = delete;
      connection_attempt( connection_attempt&& ) noexcept = default;
      auto operator=( const connection_attempt& ) -> connection_attempt& = delete;
      auto operator=( connection_attempt&& ) noexcept -> connection_attempt& = default;
      ~connection_attempt() = default;

      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> std::shared_ptr< connection >;
   };

}  // namespace tao::pq

#endif
