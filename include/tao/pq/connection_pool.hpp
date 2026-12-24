// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CONNECTION_POOL_HPP
#define TAO_PQ_CONNECTION_POOL_HPP

#include <chrono>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <tao/pq/connection.hpp>
#include <tao/pq/connection_parameters.hpp>
#include <tao/pq/connection_pool_attempt.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/log.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/session_reset.hpp>
#include <tao/pq/statement_type.hpp>
#include <tao/pq/text_type.hpp>
#include <tao/pq/transaction_retry_options.hpp>

namespace tao::pq
{
   struct connection_pool_statistics
   {
      std::size_t idle = 0;
      std::size_t borrowed = 0;
      std::size_t creating = 0;
      std::size_t processing = 0;

      [[nodiscard]] auto total() const noexcept -> std::size_t
      {
         return idle + borrowed + creating + processing;
      }
   };

   struct connection_pool_snapshot
   {
      connection_pool_statistics statistics;
      std::vector< std::chrono::steady_clock::time_point > idle_created_at;
   };

   struct connection_pool_options
   {
      std::function< bool( const pq::connection& ) > validate = {};
      std::function< void( pq::connection& ) > initialize = {};
      std::optional< std::size_t > max_connections = std::nullopt;
      std::optional< std::size_t > max_idle_connections = std::nullopt;
      std::function< void() > on_change = {};
      session_reset reset = session_reset::preserve;
   };

   class connection_pool final
      : public std::enable_shared_from_this< connection_pool >
   {
   private:
      using configuration = std::variant< std::string, connection_parameters >;

      const configuration m_connection_info;
      const connection_pool_options m_options;
      std::optional< std::chrono::milliseconds > m_timeout;
      std::function< poll::callback > m_poll;
      mutable std::mutex m_log_mutex;
      std::shared_ptr< const pq::log > m_log;

      mutable std::mutex m_mutex;
      // Idle entries have a detached deleter. Checkout attaches it to this pool.
      std::list< std::shared_ptr< pq::connection > > m_idle;
      std::size_t m_borrowed = 0;
      std::size_t m_creating = 0;
      std::size_t m_adding = 0;  // Subset of m_creating reserved for the idle list.
      std::size_t m_processing = 0;

      struct deleter;
      struct change_notification;
      class reservation;
      class checkout_state;
      friend class connection_pool_attempt;

      enum class checkout
      {
         idle_only,
         allow_creation
      };

      [[nodiscard]] auto statistics_unlocked() const noexcept -> connection_pool_statistics;
      [[nodiscard]] auto idle_space_unlocked() const noexcept -> bool;
      [[nodiscard]] auto capacity_available_unlocked() const noexcept -> bool;
      [[nodiscard]] static auto reusable( const pq::connection& c ) noexcept -> bool;
      [[nodiscard]] auto is_valid( const pq::connection& c ) const noexcept -> bool;
      void notify_change() const noexcept;
      void log_discard( const pq::connection& c ) const noexcept;
      void return_connection( std::unique_ptr< pq::connection > c ) noexcept;
      [[nodiscard]] auto open_connection( std::optional< std::chrono::steady_clock::time_point > deadline = std::nullopt ) const -> std::shared_ptr< pq::connection >;

      static void reset_checkout_state( pq::connection& c ) noexcept;
      void initialize_session( const std::shared_ptr< pq::connection >& c ) const;
      void initialize_connection( const std::shared_ptr< pq::connection >& c, std::optional< std::chrono::milliseconds > timeout, const std::function< poll::callback >& poll, const std::shared_ptr< const pq::log >& snapshot ) const;
      static void configure( pq::connection& c, std::optional< std::chrono::milliseconds > timeout, std::function< poll::callback > poll, const std::shared_ptr< const pq::log >& snapshot );
      [[nodiscard]] auto borrow( checkout mode, std::optional< std::chrono::steady_clock::time_point > deadline = std::nullopt ) -> std::shared_ptr< pq::connection >;

      template< parameter_type A >
      [[nodiscard]] static auto capture_for_checkout( A&& a ) noexcept -> decltype( auto )
      {
         if constexpr( parameter_type_dynamic< A > ) {
            // Share the current bindings without consuming even an rvalue list.
            return std::decay_t< A >( a );
         }
         else {
            return std::forward< A >( a );
         }
      }

      // pass-key idiom
      class private_key final
      {
         private_key() = default;
         friend class connection_pool;
      };

   public:
      connection_pool( const private_key /*unused*/, configuration connection_info, connection_pool_options options = {} );

      connection_pool( const connection_pool& ) = delete;
      connection_pool( connection_pool&& ) = delete;
      void operator=( const connection_pool& ) = delete;
      void operator=( connection_pool&& ) = delete;

      template< text_type T >
      [[nodiscard]] static auto create( T&& connection_info, connection_pool_options options = {} ) -> std::shared_ptr< connection_pool >
      {
         return std::make_shared< connection_pool >( private_key(), std::string( internal::checked_text_view( connection_info ) ), std::move( options ) );
      }

      [[nodiscard]] static auto create( const connection_parameters& parameters, connection_pool_options options = {} ) -> std::shared_ptr< connection_pool >;
      [[nodiscard]] static auto create( std::initializer_list< connection_parameters::entry > entries, connection_pool_options options = {} ) -> std::shared_ptr< connection_pool >;

      [[nodiscard]] auto timeout() const noexcept -> std::optional< std::chrono::milliseconds >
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
         if( !poll_cb ) {
            poll_cb = internal::poll;
         }
         m_poll.swap( poll_cb );
      }

      void reset_poll_callback() noexcept
      {
         set_poll_callback( {} );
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
      [[nodiscard]] auto connection( std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< pq::connection >;
      [[nodiscard]] auto connection_start() -> connection_pool_attempt;
      [[nodiscard]] auto try_borrow() -> std::shared_ptr< pq::connection >;
      [[nodiscard]] auto add_connection() -> bool;

      [[nodiscard]] auto empty() const noexcept -> bool;
      [[nodiscard]] auto size() const noexcept -> std::size_t;
      [[nodiscard]] auto attached() const noexcept -> std::size_t;
      [[nodiscard]] auto statistics() const noexcept -> connection_pool_statistics;
      [[nodiscard]] auto snapshot() const -> connection_pool_snapshot;
      void erase_invalid();

      template< internal::retry_callable F >
      auto retry_transaction( F&& f, transaction_retry_options options = {} )
      {
         return pq::connection::retry_transaction_impl( shared_from_this(), f, std::move( options ) );
      }

      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      auto execute( S&& statement, As&&... as ) -> result
      {
         const internal::checked_statement checked( statement );
         // Checkout can invoke callbacks. Capture every list before it starts.
         const auto submit = [ & ]< typename... Ts >( Ts&&... args ) {
            return connection()->direct()->execute_impl( checked.get(), std::forward< Ts >( args )... );
         };
         return submit( capture_for_checkout( std::forward< As >( as ) )... );
      }
   };

}  // namespace tao::pq

#endif
