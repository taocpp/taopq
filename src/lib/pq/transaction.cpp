// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/transaction.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/pipeline.hpp>

namespace tao::pq
{
   class transaction::subtransaction_base
      : public transaction
   {
   private:
      std::shared_ptr< pq::transaction_base > m_previous;

   protected:
      explicit subtransaction_base( const std::shared_ptr< pq::connection >& connection )
         : transaction( connection ),
           m_previous( m_connection->m_current_transaction->shared_from_this() )
      {
         m_connection->m_current_transaction = this;
      }

      ~subtransaction_base() override
      {
         if( m_connection ) {
            m_connection->m_current_transaction = m_previous.get();  // LCOV_EXCL_LINE
         }
      }

      [[nodiscard]] auto v_is_direct() const noexcept -> bool final
      {
         return false;
      }

      void v_reset() noexcept final
      {
         m_connection->m_current_transaction = m_previous.get();
         m_previous.reset();
         m_connection.reset();
      }

   public:
      subtransaction_base( const subtransaction_base& ) = delete;
      subtransaction_base( subtransaction_base&& ) = delete;
      void operator=( const subtransaction_base& ) = delete;
      void operator=( subtransaction_base&& ) = delete;
   };

   class transaction::top_level_subtransaction final
      : public subtransaction_base
   {
   public:
      top_level_subtransaction( const std::shared_ptr< pq::connection >& connection, std::string& statement )
         : subtransaction_base( connection )
      {
         check_start( transaction_status::idle );
         statement = "START TRANSACTION";
      }

      ~top_level_subtransaction() override
      {
         if( m_connection && m_connection->attempt_rollback() ) {
            rollback_in_dtor();
         }
      }

      top_level_subtransaction( const top_level_subtransaction& ) = delete;
      top_level_subtransaction( top_level_subtransaction&& ) = delete;
      void operator=( const top_level_subtransaction& ) = delete;
      void operator=( top_level_subtransaction&& ) = delete;

   private:
      void v_commit() override
      {
         commit_top_level();
      }

      void v_rollback( const internal::deadline end ) override
      {
         execute_control( "ROLLBACK TRANSACTION", end, transaction_status::idle );
      }
   };

   class transaction::nested_subtransaction final
      : public subtransaction_base
   {
   private:
      std::string m_release;
      std::string m_rollback;

   public:
      nested_subtransaction( const std::shared_ptr< pq::connection >& connection, std::string& statement )
         : subtransaction_base( connection )
      {
         check_start( transaction_status::in_transaction );
         if( connection->m_savepoint_id == std::numeric_limits< std::uint64_t >::max() ) {
            throw pq::error( "savepoint identifiers exhausted" );
         }
         // Prepare both cleanup commands before creating the server-side savepoint.
         statement = std::format( "SAVEPOINT \"TAOPQ_{}\"", ++connection->m_savepoint_id );
         m_release = "RELEASE " + statement;
         m_rollback = "ROLLBACK TO " + statement;
      }

      ~nested_subtransaction() override
      {
         if( m_connection && m_connection->attempt_rollback() ) {
            rollback_in_dtor();
         }
      }

      nested_subtransaction( const nested_subtransaction& ) = delete;
      nested_subtransaction( nested_subtransaction&& ) = delete;
      void operator=( const nested_subtransaction& ) = delete;
      void operator=( nested_subtransaction&& ) = delete;

   private:
      [[nodiscard]] auto v_savepoint() const noexcept -> savepoint_commands override
      {
         return { m_release.c_str(), m_rollback.c_str() };
      }

      void v_commit() override
      {
         execute_control( m_release.c_str(), operation_deadline(), transaction_status::in_transaction );
      }

      void v_rollback( const internal::deadline end ) override
      {
         execute_control( m_rollback.c_str(), end, transaction_status::in_transaction );
         // PostgreSQL keeps the target savepoint active after ROLLBACK TO.
         execute_control( m_release.c_str(), end, transaction_status::in_transaction );
      }
   };

   // blocker for table_reader and table_writer
   class transaction::transaction_guard final
      : public subtransaction_base
   {
   public:
      explicit transaction_guard( const std::shared_ptr< pq::connection >& connection )
         : subtransaction_base( connection )
      {}

   private:
      // LCOV_EXCL_START
      void v_commit() override {}
      void v_rollback( const internal::deadline /*unused*/ ) override {}
      // LCOV_EXCL_STOP
   };

   auto transaction::acquire_guard( const std::shared_ptr< transaction >& parent ) -> std::shared_ptr< transaction >
   {
      if( !parent ) {
         throw std::invalid_argument( "missing transaction" );
      }
      parent->check_current_transaction();
      const auto& c = parent->m_connection;
      if( !c->is_open() ) {
         throw pq::connection_error( "connection closed before starting COPY" );
      }
      const auto status = c->effective_transaction_status();
      const bool ready = status == transaction_status::in_transaction || ( parent->v_is_direct() && status == transaction_status::idle );
      if( !ready || c->pipeline_status() != pipeline_status::off ) {
         throw std::logic_error( "invalid connection state for starting COPY" );
      }
      return std::make_shared< transaction_guard >( c );
   }

   auto transaction::subtransaction() -> std::shared_ptr< transaction >
   {
      std::string statement;
      auto tr = make_child( statement );
      try {
         tr->execute_control( statement.c_str(), tr->operation_deadline(), transaction_status::in_transaction );
      }
      catch( ... ) {
         // No confirmed savepoint exists for the child's destructor to roll back.
         tr->v_reset();
         throw;
      }
      return tr;
   }

   auto transaction::subtransaction_start() -> transaction_attempt
   {
      const internal::nonblocking_guard cleanup( m_connection );
      std::string statement;
      const auto tr = make_child( statement );
      return { tr, statement.c_str() };
   }

   auto transaction::make_child( std::string& statement ) -> std::shared_ptr< transaction >
   {
      check_current_transaction();
      if( v_is_direct() ) {
         return std::make_shared< top_level_subtransaction >( m_connection, statement );
      }
      return std::make_shared< nested_subtransaction >( m_connection, statement );
   }

   auto transaction::pipeline() -> std::shared_ptr< pq::pipeline >
   {
      const internal::nonblocking_guard cleanup( m_connection );
      check_current_transaction();
      return std::make_shared< pq::pipeline >( pq::pipeline::private_key(), m_connection );
   }

   auto internal::is_commit_rejection( const char* severity, const char* state ) noexcept -> bool
   {
      // Only a server ERROR with a usable SQLSTATE can establish rejection.
      if( !severity || std::string_view( severity ) != "ERROR" || !state ) {
         return false;
      }
      const std::string_view code = state;
      return is_valid_sqlstate( code ) && !code.starts_with( "08" ) && code != "40003";
   }

   namespace
   {
      enum class commit_outcome
      {
         committed,
         rolled_back,
         rejected
      };

      [[nodiscard]] auto classify_commit( PGresult* result ) -> commit_outcome
      {
         if( !result ) {
            throw pq::error( "missing COMMIT response" );
         }
         if( PQresultStatus( result ) == PGRES_COMMAND_OK ) {
            const std::string_view tag = PQcmdStatus( result );
            if( tag == "COMMIT" ) {
               return commit_outcome::committed;
            }
            if( tag == "ROLLBACK" ) {
               return commit_outcome::rolled_back;
            }
         }
         if( PQresultStatus( result ) == PGRES_FATAL_ERROR ) {
            const auto* severity = PQresultErrorField( result, PG_DIAG_SEVERITY_NONLOCALIZED );
            const auto* state = PQresultErrorField( result, PG_DIAG_SQLSTATE );
            if( internal::is_commit_rejection( severity, state ) ) {
               return commit_outcome::rejected;
            }
            internal::throw_sqlstate( result );
         }
         throw pq::error( "unexpected COMMIT response" );
      }

      void report_commit( const transaction& tr, const commit_outcome outcome, const PGresult* result )
      {
         if( outcome == commit_outcome::rejected ) {
            internal::throw_sqlstate( result );
         }
         if( outcome == commit_outcome::rolled_back ) {
            const auto c = tr.connection();
            internal::log_dispatch( c->log_handler(), &log::transaction ).cleanup( *c, &log::transaction_t::commit_rolled_back, tr );
            throw pq::commit_rolled_back( "COMMIT rolled back an aborted transaction" );
         }
      }

      void check_control_result( const PGresult* result )
      {
         if( !result ) {
            throw pq::error( "missing transaction command response" );
         }
         const auto status = PQresultStatus( result );
         if( status == PGRES_FATAL_ERROR ) {
            internal::throw_sqlstate( result );
         }
         if( status != PGRES_COMMAND_OK ) {
            throw pq::error( std::format( "unexpected transaction command result: {}", PQresStatus( status ) ) );
         }
      }

      void check_drain_result( const PGresult* result )
      {
         switch( PQresultStatus( result ) ) {
            case PGRES_COPY_IN:
            case PGRES_COPY_OUT:
            case PGRES_COPY_BOTH:
               throw std::logic_error( "cannot drain an active COPY during rollback" );
            default:
               break;
         }
      }
   }  // namespace

   void transaction::throw_commit_unknown()
   {
      m_connection->invalidate();
      internal::log_dispatch( m_connection->log_handler(), &log::transaction ).cleanup( *m_connection, &log::transaction_t::commit_outcome_unknown, *this );
      std::throw_with_nested( pq::transaction_outcome_unknown( "transaction outcome unknown after COMMIT" ) );
   }

   void transaction::send_control( const char* statement, const internal::deadline end, const bool commit )
   {
      try {
         send_impl( &end, { statement } );
      }
      catch( const timeout_reached& ) {
         // Submission checks run before libpq can see the command.
         throw;
      }
      catch( ... ) {
         if( commit ) {
            throw_commit_unknown();
         }
         m_connection->invalidate();
         throw;
      }
   }

   void transaction::commit_top_level()
   {
      if( !m_connection->is_open() ) {
         throw pq::connection_error( "connection closed before COMMIT" );
      }
      const auto end = m_connection->operation_deadline();
      std::unique_ptr< PGresult, decltype( &PQclear ) > result( nullptr, &PQclear );
      commit_outcome outcome;
      send_control( "COMMIT TRANSACTION", end, true );
      try {
         result = m_connection->get_result( end );
         outcome = classify_commit( result.get() );
      }
      catch( ... ) {
         throw_commit_unknown();
      }

      // A failure while draining the response cannot change the confirmed outcome.
      try {
         m_connection->consume_empty_result( end );
         if( !m_connection->is_idle() ) {
            throw pq::error( "connection not idle after COMMIT" );
         }
      }
      catch( ... ) {
         m_connection->invalidate();
         internal::log_dispatch( m_connection->log_handler(), &log::transaction ).cleanup( *m_connection, &log::transaction_t::commit_cleanup_failed, *this );
      }
      report_commit( *this, outcome, result.get() );
   }

   void transaction::check_start( const transaction_status expected ) const
   {
      if( !m_connection->is_open() ) {
         throw pq::connection_error( "connection closed before starting transaction" );
      }
      if( m_connection->pipeline_status() != pipeline_status::off || m_connection->effective_transaction_status() != expected ) {
         throw std::logic_error( "invalid connection state for starting transaction" );
      }
   }

   void transaction::check_finish() const
   {
      check_current_transaction();
      if( m_managed ) {
         throw std::logic_error( "cannot finish a transaction managed by retry_transaction()" );
      }
      if( m_connection->is_open() ) {
         if( in_pipeline() ) {
            throw std::logic_error( "cannot finish transaction in pipeline mode" );
         }
         if( v_is_direct() ) {
            if( m_pending_result ) {
               throw std::logic_error( "cannot finish direct transaction with pending results" );
            }
         }
         else if( m_connection->is_idle() ) {
            throw std::logic_error( "no active database transaction" );
         }
      }
   }

   void transaction::check_commit() const
   {
      check_finish();
      if( !v_is_direct() ) {
         const auto status = m_connection->effective_transaction_status();
         if( status == transaction_status::active ) {
            throw std::logic_error( "cannot commit with pending results" );
         }
         if( status == transaction_status::error && v_savepoint().release ) {
            throw std::logic_error( "cannot release an aborted savepoint" );
         }
      }
   }

   void transaction::commit()
   {
      const auto keep_alive = shared_from_this();
      check_commit();
      try {
         v_commit();
      }
      catch( const timeout_reached& ) {
         // A rejected submission leaves the transaction current.
         if( !m_connection->is_open() ) {
            v_reset();
         }
         throw;
      }
      catch( ... ) {
         v_reset();
         throw;
      }
      v_reset();
   }

   void transaction::execute_control( const char* statement, const internal::deadline end, const transaction_status expected )
   {
      if( !m_connection->is_open() ) {
         throw pq::connection_error( "connection closed before transaction command" );
      }
      send_control( statement, end, false );
      try {
         const auto result = m_connection->get_result( end );
         check_control_result( result.get() );
         m_connection->consume_empty_result( end );
         if( m_connection->transaction_status() != expected ) {
            throw pq::error( "unexpected transaction state after transaction command" );
         }
      }
      catch( ... ) {
         m_connection->invalidate();
         throw;
      }
   }

   void transaction::rollback_impl()
   {
      const auto end = m_connection->operation_deadline();
      if( !v_is_direct() && m_connection->effective_transaction_status() == transaction_status::active ) {
         m_connection->check_deadline( end );
         m_connection->m_partial_result.reset();
         // Consume the entire response, including the final null separator.
         // A server error also needs draining before ROLLBACK can be sent.
         while( const auto result = m_connection->get_result( end ) ) {
            check_drain_result( result.get() );
            m_connection->check_deadline( end );
         }
      }
      v_rollback( end );
   }

   void transaction::rollback()
   {
      const auto keep_alive = shared_from_this();
      check_finish();
      try {
         rollback_impl();
      }
      catch( ... ) {
         m_connection->invalidate();
         v_reset();
         throw;
      }
      v_reset();
   }

   void transaction::rollback_in_dtor() noexcept
   {
      // A nonblocking operation can also release the last owner of a
      // synchronously created parent. Neither case may wait for rollback.
      if( !m_rollback_on_destruction || m_connection->m_nonblocking_cleanup ) {
         const internal::log_dispatch logger( m_connection->log_handler(), &log::transaction );
         m_connection->invalidate();
         logger.cleanup( *m_connection, &log::transaction_t::abandoned, *this );
         v_reset();
         return;
      }
      try {
         check_finish();
         rollback_impl();
      }
      catch( ... ) {
         // Never expose a transaction or savepoint whose rollback was skipped.
         m_connection->invalidate();
         internal::log_dispatch( m_connection->log_handler(), &log::transaction ).cleanup( *m_connection, &log::transaction_t::destructor_rollback_failed, *this );
      }
      v_reset();
   }

   namespace internal
   {
      class transaction_operation final
      {
         enum class phase
         {
            local,
            drain,
            command,
            separator
         };

         std::shared_ptr< transaction > m_tr;
         phase m_phase = phase::local;
         bool m_start = false;
         bool m_commit = false;
         bool m_write = false;
         // A savepoint owns its command strings for the lifetime of m_tr.
         const char* m_release = nullptr;
         std::unique_ptr< PGresult, decltype( &PQclear ) > m_result{ nullptr, &PQclear };
         std::optional< commit_outcome > m_outcome;

         void send( const char* sql )
         {
            m_phase = phase::command;
            m_write = true;
            m_tr->m_connection->send_params( { sql }, 0, nullptr, nullptr, nullptr, nullptr );
         }

         void rollback()
         {
            const auto commands = m_tr->v_savepoint();
            m_release = commands.release;
            send( commands.rollback ? commands.rollback : "ROLLBACK TRANSACTION" );
         }

         void invalidate() const noexcept
         {
            auto& c = *m_tr->m_connection;
            c.invalidate();
            if( m_commit ) {
               log_dispatch( c.log_handler(), &log::transaction ).cleanup( c, m_outcome ? &log::transaction_t::commit_cleanup_failed : &log::transaction_t::commit_outcome_unknown, *m_tr );
            }
         }

         void reset() noexcept
         {
            const nonblocking_guard cleanup( m_tr->m_connection );
            const auto tr = std::move( m_tr );
            tr->m_connection->m_operation_active = false;
            tr->v_reset();
         }

         [[noreturn]] void fail()
         {
            invalidate();
            reset();
            if( m_commit ) {
               std::throw_with_nested( pq::transaction_outcome_unknown( "transaction outcome unknown after COMMIT" ) );
            }
            throw;
         }

         auto advance( connection& c ) -> bool
         {
            if( m_phase == phase::local ) {
               return true;
            }
            if( !c.is_open() ) {
               throw connection_error( "connection closed during transaction command" );
            }
            bool consumed = false;
            while( true ) {
               if( m_write ) {
                  m_write = c.flush_impl();
               }
               std::unique_ptr< PGresult, decltype( &PQclear ) > result( nullptr, &PQclear );
               // Process buffered confirmations before attempting another socket read.
               if( !c.read_result( result, nullptr ) ) {
                  if( consumed ) {
                     return false;
                  }
                  c.consume_input_impl();
                  consumed = true;
                  continue;
               }
               if( m_phase == phase::drain ) {
                  if( result ) {
                     check_drain_result( result.get() );
                  }
                  else {
                     rollback();
                  }
                  continue;
               }
               if( m_phase == phase::command ) {
                  if( m_commit ) {
                     m_outcome = classify_commit( result.get() );
                     m_result = std::move( result );
                  }
                  else {
                     check_control_result( result.get() );
                  }
                  m_phase = phase::separator;
                  continue;
               }
               const auto expected = m_start || m_tr->v_savepoint().release ? transaction_status::in_transaction : transaction_status::idle;
               if( result || c.transaction_status() != expected ) {
                  throw pq::error( "unexpected end of transaction command response" );
               }
               if( !m_release ) {
                  return true;
               }
               send( std::exchange( m_release, nullptr ) );
            }
         }

      public:
         explicit transaction_operation( const std::shared_ptr< transaction >& tr ) noexcept
            : m_tr( tr )
         {
            tr->m_connection->m_operation_active = true;
         }

         ~transaction_operation()
         {
            if( m_tr ) {
               invalidate();
               reset();
            }
         }

         transaction_operation( const transaction_operation& ) = delete;
         transaction_operation( transaction_operation&& ) = delete;
         void operator=( const transaction_operation& ) = delete;
         void operator=( transaction_operation&& ) = delete;

         void start( const char* statement )
         {
            m_start = true;
            send( statement );
         }

         void finish( const bool commit )
         {
            if( m_tr->v_is_direct() ) {
               return;
            }
            auto& c = *m_tr->m_connection;
            if( !c.is_open() ) {
               throw connection_error( "connection closed before transaction command" );
            }
            try {
               if( commit ) {
                  const auto release = m_tr->v_savepoint().release;
                  m_commit = !release;
                  send( release ? release : "COMMIT TRANSACTION" );
               }
               else if( c.effective_transaction_status() == transaction_status::active ) {
                  c.m_partial_result.reset();
                  m_phase = phase::drain;
                  m_write = true;
               }
               else {
                  rollback();
               }
            }
            catch( ... ) {
               fail();
            }
         }

         static auto active( const std::shared_ptr< transaction_operation >& op ) -> transaction_operation&
         {
            if( !op || !op->m_tr ) {
               throw std::logic_error( "inactive transaction attempt" );
            }
            return *op;
         }

         [[nodiscard]] auto interest() const -> socket_interest
         {
            return { m_tr->m_connection->socket(), true, m_write };
         }

         auto poll() -> std::shared_ptr< transaction >
         {
            const auto c = m_tr->m_connection;
            if( c->m_dispatching ) {
               throw std::logic_error( "transaction poll during callback" );
            }
            const nonblocking_guard cleanup( c );
            const recursion_guard guard( c->m_nonblocking_read, "recursive transaction poll" );
            try {
               if( !advance( *c ) ) {
                  return nullptr;
               }
            }
            catch( ... ) {
               if( !m_outcome ) {
                  fail();
               }
               // Only cleanup failed. Preserve the first result across polls.
               invalidate();
            }
            if( m_start ) {
               m_tr->m_rollback_on_destruction = false;
               c->m_operation_active = false;
               return std::move( m_tr );
            }
            const auto tr = m_tr;
            if( m_outcome ) {
               const auto result = std::move( m_result );
               try {
                  report_commit( *tr, *m_outcome, result.get() );
               }
               catch( ... ) {
                  reset();
                  throw;
               }
            }
            reset();
            return tr;
         }
      };
   }  // namespace internal

   transaction_attempt::transaction_attempt( const std::shared_ptr< transaction >& tr, const char* statement )
   {
      try {
         m_operation = std::make_shared< internal::transaction_operation >( tr );
      }
      catch( ... ) {
         // No SQL was submitted. Restore the previous owner without rollback.
         tr->v_reset();
         throw;
      }
      m_operation->start( statement );
   }

   transaction_finish_attempt::transaction_finish_attempt( const std::shared_ptr< transaction >& tr, const bool commit )
      : m_operation( std::make_shared< internal::transaction_operation >( tr ) )
   {
      m_operation->finish( commit );
   }

   auto transaction::commit_start() -> transaction_finish_attempt
   {
      const internal::nonblocking_guard cleanup( m_connection );
      check_commit();
      return { std::static_pointer_cast< transaction >( shared_from_this() ), true };
   }

   auto transaction::rollback_start() -> transaction_finish_attempt
   {
      const internal::nonblocking_guard cleanup( m_connection );
      check_finish();
      return { std::static_pointer_cast< transaction >( shared_from_this() ), false };
   }

   auto transaction_attempt::interest() const -> socket_interest
   {
      return internal::transaction_operation::active( m_operation ).interest();
   }

   auto transaction_attempt::poll() -> std::shared_ptr< transaction >
   {
      // A callback can move or destroy the public attempt.
      const auto operation = m_operation;
      return internal::transaction_operation::active( operation ).poll();
   }

   auto transaction_finish_attempt::interest() const -> socket_interest
   {
      return internal::transaction_operation::active( m_operation ).interest();
   }

   auto transaction_finish_attempt::poll() -> bool
   {
      const auto operation = m_operation;
      return internal::transaction_operation::active( operation ).poll() != nullptr;
   }

}  // namespace tao::pq
