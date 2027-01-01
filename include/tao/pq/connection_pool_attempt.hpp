// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CONNECTION_POOL_ATTEMPT_HPP
#define TAO_PQ_CONNECTION_POOL_ATTEMPT_HPP

#include <memory>

#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   class connection;

   class connection_pool_attempt final
   {
      friend class connection_pool;

      struct state;
      std::unique_ptr< state > m_state;

      explicit connection_pool_attempt( std::unique_ptr< state > s ) noexcept;

   public:
      connection_pool_attempt( const connection_pool_attempt& ) = delete;
      connection_pool_attempt( connection_pool_attempt&& ) noexcept;
      auto operator=( const connection_pool_attempt& ) -> connection_pool_attempt& = delete;
      auto operator=( connection_pool_attempt&& ) noexcept -> connection_pool_attempt&;
      ~connection_pool_attempt();

      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> std::shared_ptr< connection >;
   };

}  // namespace tao::pq

#endif
