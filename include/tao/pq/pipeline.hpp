// Copyright (c) 2024-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PIPELINE_HPP
#define TAO_PQ_PIPELINE_HPP

#include <cstddef>
#include <list>
#include <memory>
#include <optional>
#include <utility>

#include <tao/pq/internal/query_state.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/query_stream.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/statement_type.hpp>

namespace tao::pq
{
   class connection;
   class transaction;

   class pipeline final
      : public std::enable_shared_from_this< pipeline >,
        private internal::query_state
   {
   private:
      std::shared_ptr< transaction > m_previous;

      // Even after a flush returns every command result, the group still needs a Sync.
      bool m_needs_sync = false;
      std::size_t m_pending = 0;          // Unread commands in the open group.
      std::list< std::size_t > m_groups;  // Unread commands before each queued Sync.

      friend class connection;
      friend class transaction;
      friend class internal::query_state;

      enum class next_result
      {
         none,
         command,
         sync_boundary
      };

      [[nodiscard]] auto next() const noexcept -> next_result;
      void command_completed() noexcept;
      [[nodiscard]] auto sync_consumed() noexcept -> bool;
      void check_active() const;

      // pass-key idiom
      class private_key final
      {
         private_key() = default;
         friend class connection;
         friend class transaction;
      };

   public:
      pipeline( const private_key /*unused*/, const std::shared_ptr< pq::connection >& conn, std::shared_ptr< transaction > parent );
      ~pipeline();

      pipeline( const pipeline& ) = delete;
      pipeline( pipeline&& ) = delete;
      void operator=( const pipeline& ) = delete;
      void operator=( pipeline&& ) = delete;

      [[nodiscard]] auto connection() const noexcept -> std::shared_ptr< pq::connection >
      {
         return internal::query_state::connection();
      }

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      void send( S&& statement, As&&... as )
      {
         internal::query_state::send( std::forward< S >( statement ), std::forward< As >( as )... );
         ++m_pending;
         m_needs_sync = true;
      }

      void set_chunk_mode( const stream_options options )
      {
         internal::query_state::set_chunk_mode( options );
      }

      [[nodiscard]] auto has_pending_result() const noexcept -> bool;
      [[nodiscard]] auto needs_sync() const noexcept -> bool;

      [[nodiscard]] auto get_result() -> result
      {
         return internal::query_state::get_result();
      }

      [[nodiscard]] auto try_get_result() -> std::optional< result >
      {
         return internal::query_state::try_get_result();
      }

      void send_flush_request();
      void sync();
      void consume_sync();

      void finish();
   };

}  // namespace tao::pq

#endif
