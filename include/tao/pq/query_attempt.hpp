// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_QUERY_ATTEMPT_HPP
#define TAO_PQ_QUERY_ATTEMPT_HPP

#include <memory>
#include <optional>

#include <tao/pq/cancel_handle.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   class transaction;

   class query_attempt final
   {
      friend class transaction;

      struct operation;
      std::unique_ptr< operation > m_operation;

      explicit query_attempt( std::shared_ptr< transaction > tr );
      void acquire() noexcept;
      [[nodiscard]] auto active() const -> operation&;

   public:
      query_attempt( const query_attempt& ) = delete;
      query_attempt( query_attempt&& ) noexcept;
      auto operator=( const query_attempt& ) -> query_attempt& = delete;
      auto operator=( query_attempt&& ) noexcept -> query_attempt&;
      ~query_attempt();

      [[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> std::optional< result >;
   };

}  // namespace tao::pq

#endif
