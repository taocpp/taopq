// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TRANSACTION_HPP
#define TAO_PQ_TRANSACTION_HPP

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/internal/statement.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/statement_type.hpp>
#include <tao/pq/transaction_attempt.hpp>
#include <tao/pq/transaction_base.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   class pipeline;

   class transaction
      : public transaction_base
   {
   private:
      friend class connection;
      friend class transaction_attempt;
      friend class internal::transaction_operation;
      friend class connection_pool;
      friend class large_object;
      friend class table_reader;
      friend class table_writer;

      [[nodiscard]] static auto acquire_guard( const std::shared_ptr< transaction >& parent ) -> std::shared_ptr< transaction >;
      bool m_managed = false;
      bool m_rollback_on_destruction = true;

      void check_finish() const;
      void check_commit() const;
      [[nodiscard]] auto make_child( std::string& statement ) -> std::shared_ptr< transaction >;
      void rollback_impl();
      [[noreturn]] void throw_commit_unknown();
      void send_control( const char* statement, internal::deadline end, bool commit );

      template< parameter_type... As >
      auto execute_impl( const internal::statement statement, As&&... as ) -> result
      {
         const auto end = operation_deadline();
         if( in_pipeline() ) {
            throw std::logic_error( "cannot execute a synchronous statement in pipeline mode" );
         }
         transaction_base::send_impl( &end, statement, std::forward< As >( as )... );
         return get_execute_result( end );
      }

      class root_transaction_base;
      class autocommit_transaction;
      class top_level_transaction;
      class subtransaction_base;
      class top_level_subtransaction;
      class nested_subtransaction;
      class transaction_guard;

      explicit transaction( const std::shared_ptr< pq::connection >& c ) noexcept
         : transaction_base( c )
      {}

      [[nodiscard]] virtual auto v_is_direct() const noexcept -> bool = 0;

      struct savepoint_commands
      {
         const char* release = nullptr;
         const char* rollback = nullptr;
      };

      [[nodiscard]] virtual auto v_savepoint() const noexcept -> savepoint_commands
      {
         return {};
      }

      virtual void v_commit() = 0;
      virtual void v_rollback( internal::deadline end ) = 0;

      virtual void v_reset() noexcept = 0;

      void check_start( transaction_status expected ) const;
      void execute_control( const char* statement, internal::deadline end, transaction_status expected );
      void commit_top_level();
      void rollback_in_dtor() noexcept;

   public:
      [[nodiscard]] auto subtransaction() -> std::shared_ptr< transaction >;
      [[nodiscard]] auto pipeline() -> std::shared_ptr< pq::pipeline >;

      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      auto execute( S&& statement, As&&... as ) -> result
      {
         const auto keep_alive = shared_from_this();
         const internal::checked_statement checked( statement );
         return execute_impl( checked.get(), std::forward< As >( as )... );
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
