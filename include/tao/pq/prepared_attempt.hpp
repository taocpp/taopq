// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PREPARED_ATTEMPT_HPP
#define TAO_PQ_PREPARED_ATTEMPT_HPP

#include <memory>
#include <optional>

#include <tao/pq/prepared.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   class connection;

   namespace internal
   {
      class prepared_operation;
   }

   class prepare_attempt final
   {
      friend class connection;

      prepared m_id;
      std::unique_ptr< internal::prepared_operation > m_operation;

      prepare_attempt( connection& c, prepared id, const char* statement );

   public:
      prepare_attempt( const prepare_attempt& ) = delete;
      prepare_attempt( prepare_attempt&& ) noexcept;
      auto operator=( const prepare_attempt& ) -> prepare_attempt& = delete;
      auto operator=( prepare_attempt&& ) noexcept -> prepare_attempt&;
      ~prepare_attempt();

      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> std::optional< prepared >;
   };

   class describe_attempt final
   {
      friend class connection;

      std::unique_ptr< internal::prepared_operation > m_operation;

      describe_attempt( connection& c, const char* name );

   public:
      describe_attempt( const describe_attempt& ) = delete;
      describe_attempt( describe_attempt&& ) noexcept;
      auto operator=( const describe_attempt& ) -> describe_attempt& = delete;
      auto operator=( describe_attempt&& ) noexcept -> describe_attempt&;
      ~describe_attempt();

      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> std::optional< result >;
   };

   class deallocate_attempt final
   {
      friend class connection;

      std::unique_ptr< internal::prepared_operation > m_operation;

      deallocate_attempt( connection& c, const char* name );

   public:
      deallocate_attempt( const deallocate_attempt& ) = delete;
      deallocate_attempt( deallocate_attempt&& ) noexcept;
      auto operator=( const deallocate_attempt& ) -> deallocate_attempt& = delete;
      auto operator=( deallocate_attempt&& ) noexcept -> deallocate_attempt&;
      ~deallocate_attempt();

      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> bool;
   };

}  // namespace tao::pq

#endif
