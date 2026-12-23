// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PREPARED_ATTEMPT_HPP
#define TAO_PQ_PREPARED_ATTEMPT_HPP

#include <memory>
#include <optional>
#include <utility>

#include <tao/pq/prepared.hpp>
#include <tao/pq/result.hpp>

namespace tao::pq
{
   namespace internal
   {
      class prepared_operation;
   }

   class prepare_attempt final
   {
      friend class connection;

      std::shared_ptr< internal::prepared_operation > m_operation;

      explicit prepare_attempt( std::shared_ptr< internal::prepared_operation > operation ) noexcept
         : m_operation( std::move( operation ) )
      {}

   public:
      prepare_attempt( const prepare_attempt& ) = delete;
      prepare_attempt( prepare_attempt&& ) noexcept = default;
      auto operator=( const prepare_attempt& ) -> prepare_attempt& = delete;
      auto operator=( prepare_attempt&& ) noexcept -> prepare_attempt& = default;
      ~prepare_attempt() = default;

      [[nodiscard]] auto socket() const -> int;
      [[nodiscard]] auto wait_for_write() const -> bool;
      [[nodiscard]] auto poll() -> std::optional< prepared >;
   };

   class describe_attempt final
   {
      friend class connection;

      std::shared_ptr< internal::prepared_operation > m_operation;

      explicit describe_attempt( std::shared_ptr< internal::prepared_operation > operation ) noexcept
         : m_operation( std::move( operation ) )
      {}

   public:
      describe_attempt( const describe_attempt& ) = delete;
      describe_attempt( describe_attempt&& ) noexcept = default;
      auto operator=( const describe_attempt& ) -> describe_attempt& = delete;
      auto operator=( describe_attempt&& ) noexcept -> describe_attempt& = default;
      ~describe_attempt() = default;

      [[nodiscard]] auto socket() const -> int;
      [[nodiscard]] auto wait_for_write() const -> bool;
      [[nodiscard]] auto poll() -> std::optional< result >;
   };

   class deallocate_attempt final
   {
      friend class connection;

      std::shared_ptr< internal::prepared_operation > m_operation;

      explicit deallocate_attempt( std::shared_ptr< internal::prepared_operation > operation ) noexcept
         : m_operation( std::move( operation ) )
      {}

   public:
      deallocate_attempt( const deallocate_attempt& ) = delete;
      deallocate_attempt( deallocate_attempt&& ) noexcept = default;
      auto operator=( const deallocate_attempt& ) -> deallocate_attempt& = delete;
      auto operator=( deallocate_attempt&& ) noexcept -> deallocate_attempt& = default;
      ~deallocate_attempt() = default;

      [[nodiscard]] auto socket() const -> int;
      [[nodiscard]] auto wait_for_write() const -> bool;
      [[nodiscard]] auto poll() -> bool;
   };

}  // namespace tao::pq

#endif
