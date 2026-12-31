// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CANCEL_HANDLE_HPP
#define TAO_PQ_CANCEL_HANDLE_HPP

#include <memory>

#include <libpq-fe.h>

#include <tao/pq/cancel_attempt.hpp>

namespace tao::pq
{
   class connection;

   class cancel_handle final
   {
   private:
      friend class connection;

      std::weak_ptr< connection > m_connection;
      std::unique_ptr< PGcancelConn, decltype( &PQcancelFinish ) > m_cancel;

      explicit cancel_handle( connection& c );
      [[nodiscard]] auto consume() -> cancel_attempt;
      void dispatch( const connection* log_source );

   public:
      cancel_handle( const cancel_handle& ) = delete;
      cancel_handle( cancel_handle&& ) noexcept = default;
      auto operator=( const cancel_handle& ) -> cancel_handle& = delete;
      auto operator=( cancel_handle&& ) noexcept -> cancel_handle& = default;
      ~cancel_handle() = default;

      void cancel();
      [[nodiscard]] auto cancel_start() -> cancel_attempt;
   };

}  // namespace tao::pq

#endif
