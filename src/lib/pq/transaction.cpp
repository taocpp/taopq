// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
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

#include <tao/pq/access_mode.hpp>
#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/isolation_level.hpp>
#include <tao/pq/transaction_options.hpp>

#include "internal/exclusive_operation.hpp"

namespace tao::pq
{
   namespace
   {
      [[nodiscard]] inline auto isolation_level_extension( const isolation_level il ) -> const char*
      {
         switch( il ) {
            case isolation_level::default_isolation_level:
               return "";
            case isolation_level::serializable:
               return " ISOLATION LEVEL SERIALIZABLE";
            case isolation_level::repeatable_read:
               return " ISOLATION LEVEL REPEATABLE READ";
            case isolation_level::read_committed:
               return " ISOLATION LEVEL READ COMMITTED";
            case isolation_level::read_uncommitted:
               return " ISOLATION LEVEL READ UNCOMMITTED";
         }
         throw std::invalid_argument( "invalid transaction isolation level" );
      }

      [[nodiscard]] inline auto access_mode_extension( const access_mode am ) -> const char*
      {
         switch( am ) {
            case access_mode::default_access_mode:
               return "";
            case access_mode::read_write:
               return " READ WRITE";
            case access_mode::read_only:
               return " READ ONLY";
         }
         throw std::invalid_argument( "invalid transaction access mode" );
      }

      [[nodiscard]] inline auto deferrable_extension( const std::optional< bool > deferrable ) noexcept -> const char*
      {
         if( !deferrable.has_value() ) {
            return "";
         }
         return *deferrable ? " DEFERRABLE" : " NOT DEFERRABLE";
      }

   }  // namespace

   struct transaction::savepoint_commands
   {
      std::string release;
      std::string rollback;

      explicit savepoint_commands( const std::string& statement )
         : release( "RELEASE " + statement ),
           rollback( "ROLLBACK TO " + statement )
      {}
   };

   transaction::transaction( private_key /*unused*/, const std::shared_ptr< pq::connection >& c, const kind type, std::shared_ptr< transaction > previous, std::unique_ptr< savepoint_commands > savepoint ) noexcept
      : internal::query_state( c, *this ),
        m_kind( type ),
        m_previous( std::move( previous ) ),
        m_savepoint( std::move( savepoint ) )
   {
      // Registration reserves the connection. Cleanup stays detached until the server confirms the start.
      c->m_current_query = this;
   }

   auto connection::attempt_rollback() const noexcept -> bool
   {
      switch( effective_transaction_status() ) {
         // LCOV_EXCL_START
         case transaction_status::idle:
            return false;
            // LCOV_EXCL_STOP

         case transaction_status::active:
         case transaction_status::in_transaction:
         case transaction_status::error:
            return true;

         case transaction_status::unknown:
            return false;
      }
      std::unreachable();  // LCOV_EXCL_LINE
   }

   transaction::~transaction()
   {
      if( m_connection ) {
         if( ( m_kind == kind::direct ) && m_pending_result ) {
            m_connection->invalidate();
         }
         else if( ( m_cleanup != cleanup_policy::detach ) && m_connection->attempt_rollback() ) {
            rollback_in_dtor();
         }
         reset();
      }
   }

   void transaction::reset() noexcept
   {
      // Releasing the last owner of the parent can run its destructor here.
      m_connection->m_current_query = m_previous.get();
      m_previous.reset();
      m_connection.reset();
   }

   auto transaction::has_pending_result() const noexcept -> bool
   {
      return m_pending_result && m_connection && m_connection->is_open();
   }

   void transaction::require_database_transaction() const
   {
      check_query_access();
      if( ( m_kind != kind::top_level ) && ( m_kind != kind::savepoint ) ) {
         throw std::logic_error( "a database transaction or savepoint is required, use transaction() or subtransaction()" );
      }
      const auto status = m_connection->effective_transaction_status();
      if( status == transaction_status::unknown ) {
         throw pq::connection_error( "cannot use transaction because the connection is unavailable" );
      }
      if( status != transaction_status::in_transaction ) {
         throw std::logic_error( std::format( "cannot use transaction because {}", pq::connection::transaction_status_description( status ) ) );
      }
   }

   void transaction::check_root( const pq::connection& c )
   {
      c.check_protocol_access();
      if( c.m_current_query ) {
         throw std::logic_error( std::format( "connection already has a current {}", c.current_owner_description() ) );
      }
   }

   void transaction::check_start( const pq::connection& c, const transaction_status expected )
   {
      if( !c.is_open() ) {
         throw pq::connection_error( "connection closed before starting transaction" );
      }
      const auto status = c.effective_transaction_status();
      if( status != expected ) {
         const auto operation = ( expected == transaction_status::idle ) ? "start a transaction" : "create a savepoint";
         throw std::logic_error( std::format( "cannot {} because {}", operation, pq::connection::transaction_status_description( status ) ) );
      }
   }

   auto transaction::make_local_direct( pq::connection& c ) -> transaction
   {
      // Synchronous execute() never exposes the transaction or calls shared_from_this() on it.
      check_root( c );
      return transaction( private_key(), c.shared_from_this(), kind::direct, nullptr, nullptr );
   }

   auto transaction::make_direct( const std::shared_ptr< pq::connection >& c ) -> std::shared_ptr< transaction >
   {
      return std::make_shared< transaction >( private_key(), c, kind::direct, nullptr, nullptr );
   }

   auto transaction::make_top_level( const std::shared_ptr< pq::connection >& c, const transaction_options options, std::string& statement ) -> std::shared_ptr< transaction >
   {
      check_start( *c, transaction_status::idle );
      statement = std::format( "START TRANSACTION{}{}{}", isolation_level_extension( options.isolation ), access_mode_extension( options.access ), deferrable_extension( options.deferrable ) );
      return std::make_shared< transaction >( private_key(), c, kind::top_level, nullptr, nullptr );
   }

   auto transaction::make_child( std::string& statement ) -> std::shared_ptr< transaction >
   {
      check_query_access();
      auto parent = shared_from_this();
      if( m_kind == kind::direct ) {
         check_start( *m_connection, transaction_status::idle );
         statement = "START TRANSACTION";
         return std::make_shared< transaction >( private_key(), m_connection, kind::top_level, std::move( parent ), nullptr );
      }
      check_start( *m_connection, transaction_status::in_transaction );
      if( m_connection->m_savepoint_id == std::numeric_limits< std::uint64_t >::max() ) {
         throw pq::error( "savepoint identifiers exhausted" );
      }
      // Allocate both cleanup commands before registering or submitting the savepoint.
      statement = std::format( "SAVEPOINT \"TAOPQ_{}\"", ++m_connection->m_savepoint_id );
      return std::make_shared< transaction >( private_key(), m_connection, kind::savepoint, std::move( parent ), std::make_unique< savepoint_commands >( statement ) );
   }

   auto transaction::acquire_copy_guard( const std::shared_ptr< transaction >& parent ) -> std::shared_ptr< transaction >
   {
      if( !parent ) {
         throw std::invalid_argument( "missing transaction" );
      }
      parent->check_query_access();
      const auto& c = parent->m_connection;
      if( !c->is_open() ) {
         throw pq::connection_error( "connection closed before starting COPY" );
      }
      const auto status = c->effective_transaction_status();
      const bool idle_direct = ( parent->m_kind == kind::direct ) && ( status == transaction_status::idle );
      if( ( status != transaction_status::in_transaction ) && !idle_direct ) {
         throw std::logic_error( std::format( "cannot start COPY because {}", pq::connection::transaction_status_description( status ) ) );
      }
      return std::make_shared< transaction >( private_key(), c, kind::copy_guard, parent->shared_from_this(), nullptr );
   }

   void transaction::start( const char* statement )
   {
      execute_control( statement, operation_deadline(), transaction_status::in_transaction );
      m_cleanup = cleanup_policy::rollback;
   }

   auto connection::direct() -> std::shared_ptr< pq::transaction >
   {
      pq::transaction::check_root( *this );
      return pq::transaction::make_direct( shared_from_this() );
   }

   auto connection::transaction( const transaction_options options ) -> std::shared_ptr< pq::transaction >
   {
      pq::transaction::check_root( *this );
      std::string statement;
      auto tr = pq::transaction::make_top_level( shared_from_this(), options, statement );
      tr->start( statement.c_str() );
      return tr;
   }

   auto connection::transaction_start( const transaction_options options ) -> transaction_attempt
   {
      pq::transaction::check_root( *this );
      std::string statement;
      const auto tr = pq::transaction::make_top_level( shared_from_this(), options, statement );
      return { tr, statement.c_str() };
   }

   auto transaction::subtransaction() -> std::shared_ptr< transaction >
   {
      std::string statement;
      auto tr = make_child( statement );
      tr->start( statement.c_str() );
      return tr;
   }

   auto transaction::subtransaction_start() -> transaction_attempt
   {
      std::string statement;
      const auto tr = make_child( statement );
      return { tr, statement.c_str() };
   }

   connection::retry_deadline_guard::retry_deadline_guard( connection& c, const std::chrono::steady_clock::time_point deadline ) noexcept
      : m_connection( c ),
        m_previous( c.m_deadline ),
        m_previous_limit( c.m_deadline_limit )
   {
      c.m_deadline_limit = deadline;
      c.m_deadline = deadline;
   }

   connection::retry_deadline_guard::~retry_deadline_guard()
   {
      m_connection.m_deadline = m_previous;
      m_connection.m_deadline_limit = m_previous_limit;
   }

   void connection::check_retry_deadline( const std::optional< std::chrono::steady_clock::time_point >& deadline, const bool replay )
   {
      if( deadline && ( std::chrono::steady_clock::now() >= *deadline ) ) {
         if( replay ) {
            std::throw_with_nested( timeout_reached( "deadline expired before transaction retry" ) );
         }
         throw timeout_reached( "transaction deadline expired" );
      }
   }

   auto connection::cleanup_attempt( const std::shared_ptr< pq::transaction >& tr ) -> bool
   {
      if( !tr->m_connection ) {
         // Only the helper can finish the transaction. A typed rejection from
         // COMMIT has already ended it, even if response cleanup failed.
         return true;
      }
      tr->m_managed = false;
      if( !is_open() ) {
         return false;
      }
      if( ( m_current_query != tr.get() ) || is_idle() ) {
         // An escaped child or manual transaction control prevents safe rollback.
         invalidate();
         return false;
      }
      // An exception from another connection must not replay a healthy transaction.
      const bool failed = ( transaction_status() == pq::transaction_status::error ) && ( tr.use_count() == 1 );
      std::exception_ptr rollback_error;
      try {
         tr->rollback();
         return failed;
      }
      catch( ... ) {
         rollback_error = std::current_exception();
         // A pending operation can reject rollback before it closes the connection.
         invalidate();
      }
      // Outside the rollback handler, the original exception is current again.
      throw rollback_failed( std::current_exception(), std::move( rollback_error ) );
   }

   auto internal::is_commit_rejection( const char* severity, const char* state ) noexcept -> bool
   {
      // Only a server ERROR with a usable SQLSTATE can establish rejection.
      if( !severity || ( std::string_view( severity ) != "ERROR" ) || !state ) {
         return false;
      }
      const std::string_view code = state;
      // Connection exceptions (08) and unknown statement completion (40003) cannot confirm rejection.
      return is_valid_sqlstate( code ) && !code.starts_with( "08" ) && ( code != "40003" );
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
            internal::log_dispatch( *c, &log::transaction ).cleanup( *c, &log::transaction_t::commit_rolled_back, tr );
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
      internal::log_dispatch( *m_connection, &log::transaction ).cleanup( *m_connection, &log::transaction_t::commit_outcome_unknown, *this );
      std::throw_with_nested( pq::transaction_outcome_unknown( "transaction outcome unknown after COMMIT" ) );
   }

   void transaction::send_control( const char* statement, const internal::deadline end, const bool commit )
   {
      try {
         check_query_access();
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

   struct transaction::finish_commands
   {
      const char* first;
      const char* release;
      transaction_status expected;
   };

   auto transaction::commands( const bool commit ) const noexcept -> finish_commands
   {
      if( m_kind == kind::savepoint ) {
         const auto* release = m_savepoint->release.c_str();
         if( commit ) {
            return { release, nullptr, transaction_status::in_transaction };
         }
         // ROLLBACK TO keeps the target savepoint active until RELEASE.
         return { m_savepoint->rollback.c_str(), release, transaction_status::in_transaction };
      }
      return { commit ? "COMMIT TRANSACTION" : "ROLLBACK TRANSACTION", nullptr, transaction_status::idle };
   }

   void transaction::commit_top_level( const char* statement )
   {
      if( !m_connection->is_open() ) {
         throw pq::connection_error( "connection closed before COMMIT" );
      }
      const auto end = m_connection->operation_deadline();
      internal::native_result result;
      commit_outcome outcome;
      send_control( statement, end, true );
      try {
         result = m_connection->read_native_result( end );
         outcome = classify_commit( result.get() );
      }
      catch( ... ) {
         throw_commit_unknown();
      }

      // A failure while draining the response cannot change the confirmed outcome.
      try {
         m_connection->expect_response_end( end );
         if( !m_connection->is_idle() ) {
            throw pq::error( "connection not idle after COMMIT" );
         }
      }
      catch( ... ) {
         m_connection->invalidate();
         internal::log_dispatch( *m_connection, &log::transaction ).cleanup( *m_connection, &log::transaction_t::commit_cleanup_failed, *this );
      }
      report_commit( *this, outcome, result.get() );
   }

   void transaction::check_finish() const
   {
      check_query_access();
      if( m_kind == kind::copy_guard ) {
         throw std::logic_error( "cannot finish a COPY guard" );
      }
      if( m_managed ) {
         throw std::logic_error( "cannot finish a transaction managed by retry_transaction()" );
      }
      if( m_connection->is_open() ) {
         if( m_kind == kind::direct ) {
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
      if( m_kind != kind::direct ) {
         const auto status = m_connection->effective_transaction_status();
         if( status == transaction_status::active ) {
            throw std::logic_error( "cannot commit with pending results" );
         }
         if( ( status == transaction_status::error ) && ( m_kind == kind::savepoint ) ) {
            throw std::logic_error( "cannot release an aborted savepoint" );
         }
      }
   }

   void transaction::commit()
   {
      check_commit();
      try {
         if( m_kind != kind::direct ) {
            const auto sql = commands( true );
            if( m_kind == kind::top_level ) {
               commit_top_level( sql.first );
            }
            else {
               execute_control( sql.first, operation_deadline(), sql.expected );
            }
         }
      }
      catch( const timeout_reached& ) {
         // A rejected submission leaves the transaction current.
         if( !m_connection->is_open() ) {
            reset();
         }
         throw;
      }
      catch( ... ) {
         reset();
         throw;
      }
      reset();
   }

   void transaction::execute_control( const char* statement, const internal::deadline end, const transaction_status expected )
   {
      if( !m_connection->is_open() ) {
         throw pq::connection_error( "connection closed before transaction command" );
      }
      send_control( statement, end, false );
      try {
         const auto result = m_connection->read_native_result( end );
         check_control_result( result.get() );
         m_connection->expect_response_end( end );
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
      if( m_kind == kind::direct ) {
         return;
      }
      const auto end = m_connection->operation_deadline();
      if( m_connection->effective_transaction_status() == transaction_status::active ) {
         m_connection->check_deadline( end );
         m_pending_result = false;
         m_connection->m_partial_result.reset();
         // Consume the entire response, including the final null separator.
         // A server error also needs draining before ROLLBACK can be sent.
         while( const auto result = m_connection->read_native_result( end ) ) {
            check_drain_result( result.get() );
            m_connection->check_deadline( end );
         }
      }
      const auto sql = commands( false );
      execute_control( sql.first, end, sql.expected );
      if( sql.release ) {
         execute_control( sql.release, end, sql.expected );
      }
   }

   void transaction::rollback()
   {
      check_finish();
      try {
         rollback_impl();
      }
      catch( ... ) {
         m_connection->invalidate();
         reset();
         throw;
      }
      reset();
   }

   void transaction::rollback_in_dtor() noexcept
   {
      // A nonblocking operation can also release the last owner of a
      // synchronously created parent. Neither case may wait for rollback.
      if( ( m_cleanup == cleanup_policy::abandon ) || m_connection->m_nonblocking_cleanup ) {
         m_connection->invalidate();
         internal::log_dispatch( *m_connection, &log::transaction ).cleanup( *m_connection, &log::transaction_t::abandoned, *this );
         return;
      }
      try {
         check_finish();
         rollback_impl();
      }
      catch( ... ) {
         // Never expose a transaction or savepoint whose rollback was skipped.
         m_connection->invalidate();
         internal::log_dispatch( *m_connection, &log::transaction ).cleanup( *m_connection, &log::transaction_t::destructor_rollback_failed, *this );
      }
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

         struct commit_confirmation
         {
            commit_outcome outcome;
            native_result result;
         };

         exclusive_operation m_access;
         std::shared_ptr< transaction > m_tr;
         phase m_phase = phase::local;
         bool m_commit = false;
         bool m_write = false;
         transaction_status m_expected = transaction_status::in_transaction;
         // A savepoint owns its command strings for the lifetime of m_tr.
         const char* m_release = nullptr;
         std::optional< commit_confirmation > m_confirmation;

         void send_finish( const bool commit )
         {
            const auto sql = m_tr->commands( commit );
            m_commit = commit && ( m_tr->m_kind == transaction::kind::top_level );
            m_expected = sql.expected;
            m_release = sql.release;
            send( sql.first );
         }

         void invalidate() const noexcept
         {
            auto& c = m_access.get();
            c.invalidate();
            if( m_commit ) {
               log_dispatch( c, &log::transaction ).cleanup( c, m_confirmation ? &log::transaction_t::commit_cleanup_failed : &log::transaction_t::commit_outcome_unknown, *m_tr );
            }
         }

         void reset() noexcept
         {
            const auto cleanup = m_access.release();
            const auto tr = std::move( m_tr );
            tr->reset();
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
                  m_write = !c.try_flush_impl();
               }
               native_result result;
               // Process buffered confirmations before attempting another socket read.
               if( !c.read_native_result( result, nullptr ) ) {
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
                     send_finish( false );
                  }
                  continue;
               }
               if( m_phase == phase::command ) {
                  if( m_commit ) {
                     m_confirmation = commit_confirmation{ classify_commit( result.get() ), std::move( result ) };
                  }
                  else {
                     check_control_result( result.get() );
                  }
                  m_phase = phase::separator;
                  continue;
               }
               if( result || ( c.transaction_status() != m_expected ) ) {
                  throw pq::error( "unexpected end of transaction command response" );
               }
               if( !m_release ) {
                  return true;
               }
               send( std::exchange( m_release, nullptr ) );
            }
         }

         [[nodiscard]] auto guard_poll() const -> operation_poll_guard
         {
            return m_access.guard_poll( "transaction poll during callback", "recursive transaction poll" );
         }

      public:
         explicit transaction_operation( const std::shared_ptr< transaction >& tr ) noexcept
            : m_access( tr->m_connection, connection::exclusive_operation_kind::transaction ),
              m_tr( tr )
         {}

         ~transaction_operation()
         {
            if( m_access.active() ) {
               invalidate();
               reset();
            }
         }

         transaction_operation( const transaction_operation& ) = delete;
         transaction_operation( transaction_operation&& ) = delete;
         void operator=( const transaction_operation& ) = delete;
         void operator=( transaction_operation&& ) = delete;

         void send( const char* statement )
         {
            m_phase = phase::command;
            m_write = true;
            m_access.get().send_params( { statement }, 0, nullptr, nullptr, nullptr, nullptr );
         }

         void finish( const bool commit )
         {
            if( m_tr->m_kind == transaction::kind::direct ) {
               return;
            }
            auto& c = m_access.get();
            if( !c.is_open() ) {
               throw connection_error( "connection closed before transaction command" );
            }
            try {
               if( !commit && ( c.effective_transaction_status() == transaction_status::active ) ) {
                  m_tr->m_pending_result = false;
                  c.m_partial_result.reset();
                  m_phase = phase::drain;
                  m_write = true;
               }
               else {
                  send_finish( commit );
               }
            }
            catch( ... ) {
               fail();
            }
         }

         static auto active( const std::unique_ptr< transaction_operation >& op ) -> transaction_operation&
         {
            if( !op || !op->m_access.active() ) {
               throw std::logic_error( "inactive transaction attempt" );
            }
            return *op;
         }

         [[nodiscard]] auto interest() const -> socket_interest
         {
            return { m_access.get().socket(), true, m_write };
         }

         auto poll_start() -> std::shared_ptr< transaction >
         {
            const auto guard = guard_poll();
            try {
               if( !advance( m_access.get() ) ) {
                  return nullptr;
               }
            }
            catch( ... ) {
               fail();
            }
            m_tr->m_cleanup = transaction::cleanup_policy::abandon;
            const auto cleanup = m_access.release();
            return std::move( m_tr );
         }

         auto poll_finish() -> bool
         {
            const auto guard = guard_poll();
            try {
               if( !advance( m_access.get() ) ) {
                  return false;
               }
            }
            catch( ... ) {
               if( !m_confirmation ) {
                  fail();
               }
               // Only cleanup failed. Preserve the first result across polls.
               invalidate();
            }
            if( m_confirmation ) {
               const auto confirmation = std::move( *m_confirmation );
               try {
                  report_commit( *m_tr, confirmation.outcome, confirmation.result.get() );
               }
               catch( ... ) {
                  reset();
                  throw;
               }
            }
            reset();
            return true;
         }
      };
   }  // namespace internal

   transaction_attempt::transaction_attempt( const std::shared_ptr< transaction >& tr, const char* statement )
      : m_operation( std::make_unique< internal::transaction_operation >( tr ) )
   {
      m_operation->send( statement );
   }

   transaction_finish_attempt::transaction_finish_attempt( const std::shared_ptr< transaction >& tr, const bool commit )
      : m_operation( std::make_unique< internal::transaction_operation >( tr ) )
   {
      m_operation->finish( commit );
   }

   auto transaction::commit_start() -> transaction_finish_attempt
   {
      check_commit();
      return { shared_from_this(), true };
   }

   auto transaction::rollback_start() -> transaction_finish_attempt
   {
      check_finish();
      return { shared_from_this(), false };
   }

   transaction_attempt::transaction_attempt( transaction_attempt&& ) noexcept = default;

   auto transaction_attempt::operator=( transaction_attempt&& ) noexcept -> transaction_attempt& = default;

   transaction_attempt::~transaction_attempt() = default;

   auto transaction_attempt::interest() const -> socket_interest
   {
      return internal::transaction_operation::active( m_operation ).interest();
   }

   auto transaction_attempt::poll() & -> std::shared_ptr< transaction >
   {
      return internal::transaction_operation::active( m_operation ).poll_start();
   }

   transaction_finish_attempt::transaction_finish_attempt( transaction_finish_attempt&& ) noexcept = default;

   auto transaction_finish_attempt::operator=( transaction_finish_attempt&& ) noexcept -> transaction_finish_attempt& = default;

   transaction_finish_attempt::~transaction_finish_attempt() = default;

   auto transaction_finish_attempt::interest() const -> socket_interest
   {
      return internal::transaction_operation::active( m_operation ).interest();
   }

   auto transaction_finish_attempt::poll() & -> bool
   {
      return internal::transaction_operation::active( m_operation ).poll_finish();
   }

}  // namespace tao::pq
