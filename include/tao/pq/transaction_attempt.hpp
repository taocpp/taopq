// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TRANSACTION_ATTEMPT_HPP
#define TAO_PQ_TRANSACTION_ATTEMPT_HPP

#include <memory>

namespace tao::pq
{
   class transaction;

   namespace internal
   {
      class transaction_operation;
   }

   class transaction_attempt final
   {
      friend class transaction;
      friend class connection;

      std::shared_ptr< internal::transaction_operation > m_operation;

      transaction_attempt( const std::shared_ptr< transaction >& tr, const char* statement );

   public:
      transaction_attempt( const transaction_attempt& ) = delete;
      transaction_attempt( transaction_attempt&& ) noexcept = default;
      auto operator=( const transaction_attempt& ) -> transaction_attempt& = delete;
      auto operator=( transaction_attempt&& ) noexcept -> transaction_attempt& = default;
      ~transaction_attempt() = default;

      [[nodiscard]] auto socket() const -> int;
      [[nodiscard]] auto wait_for_write() const -> bool;
      [[nodiscard]] auto poll() -> std::shared_ptr< transaction >;
   };

   class transaction_finish_attempt final
   {
      friend class transaction;

      std::shared_ptr< internal::transaction_operation > m_operation;

      transaction_finish_attempt( const std::shared_ptr< transaction >& tr, bool commit );

   public:
      transaction_finish_attempt( const transaction_finish_attempt& ) = delete;
      transaction_finish_attempt( transaction_finish_attempt&& ) noexcept = default;
      auto operator=( const transaction_finish_attempt& ) -> transaction_finish_attempt& = delete;
      auto operator=( transaction_finish_attempt&& ) noexcept -> transaction_finish_attempt& = default;
      ~transaction_finish_attempt() = default;

      [[nodiscard]] auto socket() const -> int;
      [[nodiscard]] auto wait_for_write() const -> bool;
      [[nodiscard]] auto poll() -> bool;
   };

}  // namespace tao::pq

#endif
