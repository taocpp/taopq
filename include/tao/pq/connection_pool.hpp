// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CONNECTION_POOL_HPP
#define TAO_PQ_CONNECTION_POOL_HPP

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/internal/pool.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/log.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/result.hpp>

namespace tao::pq
{
   using connection_pool_statistics = internal::pool_statistics;
   using connection_pool_snapshot = internal::pool_snapshot;

   struct connection_pool_options
   {
      std::function< bool( const pq::connection& ) > validate = {};
      std::function< void( pq::connection& ) > initialize = {};
      std::optional< std::size_t > max_connections = std::nullopt;
      std::optional< std::size_t > max_idle_connections = std::nullopt;
      std::function< void() > on_change = {};
   };

   class connection_pool
      : public internal::pool< pq::connection >
   {
   private:
      const std::string m_connection_info;
      const connection_pool_options m_options;
      std::optional< std::chrono::milliseconds > m_timeout;
      std::function< poll::callback > m_poll;
      mutable std::mutex m_log_mutex;
      std::shared_ptr< const pq::log > m_log;

   protected:
      [[nodiscard]] auto v_create() const -> std::unique_ptr< pq::connection > override;

   private:
      [[nodiscard]] auto v_is_valid( pq::connection& c ) const noexcept -> bool final;
      void v_on_return( pq::connection& c ) const noexcept final;
      void v_on_discard( pq::connection& c ) const noexcept final;
      void v_on_change() const noexcept final;

      static void clear_callbacks( pq::connection& c ) noexcept;
      void configure( pq::connection& c, std::function< poll::callback > poll, const std::shared_ptr< const pq::log >& snapshot ) const;
      [[nodiscard]] auto borrow( checkout mode ) -> std::shared_ptr< pq::connection >;

      // pass-key idiom
      class private_key final
      {
         private_key() = default;
         friend class connection_pool;
      };

   public:
      connection_pool( const private_key /*unused*/, std::string_view connection_info, connection_pool_options options = {} );

      void get() const = delete;

      template< typename T = connection_pool >
      [[nodiscard]] static auto create( const std::string_view connection_info ) -> std::shared_ptr< T >
      {
         return std::make_shared< T >( private_key(), connection_info );
      }

      template< typename T = connection_pool >
      [[nodiscard]] static auto create( const std::string_view connection_info, connection_pool_options options ) -> std::shared_ptr< T >
      {
         return std::make_shared< T >( private_key(), connection_info, std::move( options ) );
      }

      [[nodiscard]] auto timeout() const noexcept -> decltype( auto )
      {
         return m_timeout;
      }

      void set_timeout( const std::chrono::milliseconds timeout ) noexcept
      {
         m_timeout = timeout;
      }

      void reset_timeout() noexcept
      {
         m_timeout = std::nullopt;
      }

      [[nodiscard]] auto poll_callback() const noexcept -> const std::function< poll::callback >&
      {
         return m_poll;
      }

      void set_poll_callback( std::function< poll::callback > poll_cb ) noexcept
      {
         m_poll = std::move( poll_cb );
      }

      void reset_poll_callback()
      {
         m_poll = internal::poll;
      }

      [[nodiscard]] auto log_handler() const noexcept -> std::shared_ptr< const pq::log >
      {
         const std::lock_guard lock( m_log_mutex );
         return m_log;
      }

      void set_log_handler( std::shared_ptr< const pq::log > log ) noexcept
      {
         const std::lock_guard lock( m_log_mutex );
         m_log.swap( log );
      }

      void reset_log_handler() noexcept
      {
         set_log_handler( nullptr );
      }

      [[nodiscard]] auto connection() -> std::shared_ptr< pq::connection >;
      [[nodiscard]] auto try_borrow() -> std::shared_ptr< pq::connection >;
      [[nodiscard]] auto add_connection() -> bool;

      template< parameter_type... As >
      auto execute( const internal::statement statement, As&&... as )
      {
         return connection()->direct()->execute( statement, std::forward< As >( as )... );
      }
   };

}  // namespace tao::pq

#endif
