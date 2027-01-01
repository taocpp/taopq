// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CANCEL_ATTEMPT_HPP
#define TAO_PQ_CANCEL_ATTEMPT_HPP

#include <memory>

#include <libpq-fe.h>

#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   class connection;

   class cancel_attempt final
   {
      friend class cancel_handle;

      // Release the native cancellation connection before returning the checkout.
      std::shared_ptr< connection > m_checkout;
      std::unique_ptr< PGcancelConn, decltype( &PQcancelFinish ) > m_cancel;
      bool m_first = true;
      bool m_write = true;

      cancel_attempt( std::shared_ptr< connection > checkout, std::unique_ptr< PGcancelConn, decltype( &PQcancelFinish ) > cancel ) noexcept;
      void check_active() const;

   public:
      cancel_attempt( const cancel_attempt& ) = delete;
      cancel_attempt( cancel_attempt&& ) noexcept = default;
      auto operator=( const cancel_attempt& ) -> cancel_attempt& = delete;
      auto operator=( cancel_attempt&& other ) noexcept -> cancel_attempt&;
      ~cancel_attempt() = default;

      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> bool;
   };

}  // namespace tao::pq

#endif
