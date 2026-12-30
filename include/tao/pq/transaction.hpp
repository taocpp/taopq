// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TRANSACTION_HPP
#define TAO_PQ_TRANSACTION_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <tao/pq/access_mode.hpp>
#include <tao/pq/internal/query_state.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/isolation_level.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/query_stream.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/statement_type.hpp>
#include <tao/pq/transaction_attempt.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   class pipeline;

   class transaction final
      : public std::enable_shared_from_this< transaction >,
        private internal::query_state
   {
   private:
      friend class connection;
      friend class pipeline;
      friend class query_attempt;
      friend class internal::transaction_operation;
      friend class connection_pool;
      friend class large_object;
      friend class table_reader;
      friend class table_writer;

      enum class kind : std::uint8_t
      {
         direct,
         top_level,
         savepoint,
         copy_guard
      };

      enum class cleanup_policy : std::uint8_t
      {
         detach,
         rollback,
         abandon
      };

      struct savepoint_commands;
      struct finish_commands;

      const kind m_kind;
      cleanup_policy m_cleanup = cleanup_policy::detach;
      bool m_managed = false;
      std::shared_ptr< transaction > m_previous;
      std::unique_ptr< savepoint_commands > m_savepoint;

      class private_key final
      {
         private_key() = default;
         friend class transaction;
      };

      static void check_root( const pq::connection& c );
      static void check_start( const pq::connection& c, transaction_status expected );
      [[nodiscard]] static auto make_local_direct( pq::connection& c ) -> transaction;
      [[nodiscard]] static auto make_direct( const std::shared_ptr< pq::connection >& c ) -> std::shared_ptr< transaction >;
      [[nodiscard]] static auto make_top_level( const std::shared_ptr< pq::connection >& c, isolation_level il, access_mode am, std::string& statement ) -> std::shared_ptr< transaction >;
      [[nodiscard]] auto make_child( std::string& statement ) -> std::shared_ptr< transaction >;
      [[nodiscard]] static auto acquire_guard( const std::shared_ptr< transaction >& parent ) -> std::shared_ptr< transaction >;

      void start( const char* statement );
      void reset() noexcept;
      void check_finish() const;
      void check_commit() const;
      [[nodiscard]] auto commands( bool commit ) const noexcept -> finish_commands;
      void commit_top_level( const char* statement );
      void rollback_impl();
      void rollback_in_dtor() noexcept;
      [[noreturn]] void throw_commit_unknown();
      void send_control( const char* statement, internal::deadline end, bool commit );
      void execute_control( const char* statement, internal::deadline end, transaction_status expected );

      template< typename... As >
      auto execute_impl( const internal::statement statement, As&&... as ) -> result
      {
         const auto end = operation_deadline();
         if( in_pipeline() ) {
            throw std::logic_error( "cannot execute a synchronous statement in pipeline mode" );
         }
         send_impl( &end, statement, std::forward< As >( as )... );
         return get_execute_result( end );
      }

   public:
      transaction( private_key, const std::shared_ptr< pq::connection >& c, kind type, std::shared_ptr< transaction > previous, std::unique_ptr< savepoint_commands > savepoint ) noexcept;
      ~transaction();

      transaction( const transaction& ) = delete;
      transaction( transaction&& ) = delete;
      void operator=( const transaction& ) = delete;
      void operator=( transaction&& ) = delete;

      [[nodiscard]] auto connection() const noexcept -> std::shared_ptr< pq::connection >
      {
         return internal::query_state::connection();
      }

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      void send( S&& statement, As&&... as )
      {
         internal::query_state::send( std::forward< S >( statement ), std::forward< As >( as )... );
      }

      void set_single_row_mode()
      {
         internal::query_state::set_single_row_mode();
      }

      void set_chunk_mode( const int rows )
      {
         internal::query_state::set_chunk_mode( rows );
      }

      [[nodiscard]] auto get_result() -> result
      {
         return internal::query_state::get_result();
      }

      [[nodiscard]] auto try_get_result() -> std::optional< result >
      {
         return internal::query_state::try_get_result();
      }

      void consume_pipeline_sync()
      {
         internal::query_state::consume_pipeline_sync();
      }

      [[nodiscard]] auto subtransaction() -> std::shared_ptr< transaction >;
      [[nodiscard]] auto pipeline() -> std::shared_ptr< pq::pipeline >;

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      auto execute( S&& statement, As&&... as ) -> result
      {
         const internal::checked_statement checked( statement );
         return execute_impl( checked.get(), std::forward< As >( as )... );
      }

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      [[nodiscard]] auto execute_start( S&& statement, As&&... as ) -> query_attempt
      {
         const internal::checked_statement checked( statement );
         check_current_transaction();
         if( in_pipeline() ) {
            throw std::logic_error( "cannot start a query attempt in pipeline mode" );
         }
         // Allocate before submission so a pending response always has an owner.
         query_attempt attempt( shared_from_this() );
         send_impl( nullptr, checked.get(), std::forward< As >( as )... );
         attempt.acquire();
         return attempt;
      }

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      [[nodiscard]] auto stream_start( const stream_options options, S&& statement, As&&... as ) -> query_stream
      {
         if( options.rows_per_chunk <= 0 ) {
            throw std::invalid_argument( "rows_per_chunk must be positive" );
         }
         // The attempt owns the pending response even if mode selection fails.
         auto attempt = execute_start( std::forward< S >( statement ), std::forward< As >( as )... );
         set_chunk_mode_impl( options.rows_per_chunk );
         return query_stream( std::move( attempt ) );
      }

      [[nodiscard]] auto subtransaction_start() -> transaction_attempt;
      [[nodiscard]] auto commit_start() -> transaction_finish_attempt;
      [[nodiscard]] auto rollback_start() -> transaction_finish_attempt;

      void commit();
      void rollback();
   };

   namespace internal
   {
      [[nodiscard]] auto is_commit_rejection( const char* severity, const char* state ) noexcept -> bool;
   }  // namespace internal

}  // namespace tao::pq

#endif
