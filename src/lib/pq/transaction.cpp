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
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/pipeline.hpp>

namespace tao::pq
{
   namespace internal
   {
      class top_level_subtransaction final
         : public subtransaction_base
      {
      public:
         explicit top_level_subtransaction( const std::shared_ptr< pq::connection >& connection )
            : subtransaction_base( connection )
         {
            execute( "START TRANSACTION" );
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
            execute_rollback( "ROLLBACK TRANSACTION", end );
         }
      };

      class nested_subtransaction final
         : public subtransaction_base
      {
      private:
         std::string m_release;
         std::string m_rollback;

      public:
         explicit nested_subtransaction( const std::shared_ptr< pq::connection >& connection )
            : subtransaction_base( connection )
         {
            if( connection->m_savepoint_id == std::numeric_limits< std::uint64_t >::max() ) {
               throw pq::error( "savepoint identifiers exhausted" );
            }
            // Prepare both cleanup commands before creating the server-side savepoint.
            const auto savepoint = std::format( "SAVEPOINT \"TAOPQ_{}\"", ++connection->m_savepoint_id );
            m_release = "RELEASE " + savepoint;
            m_rollback = "ROLLBACK TO " + savepoint;
            execute( savepoint );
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
         void v_commit() override
         {
            execute( m_release );
         }

         void v_rollback( const internal::deadline end ) override
         {
            try {
               execute_rollback( m_rollback.c_str(), end );
               // PostgreSQL keeps the target savepoint active after ROLLBACK TO.
               execute_rollback( m_release.c_str(), end );
            }
            catch( ... ) {
               m_connection->invalidate();
               throw;
            }
         }
      };

      // blocker for table_reader and table_writer
      class transaction_guard final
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

   }  // namespace internal

   auto transaction::acquire_guard( const std::shared_ptr< transaction >& parent ) -> std::shared_ptr< transaction >
   {
      if( !parent ) {
         throw std::invalid_argument( "missing transaction" );
      }
      parent->check_current_transaction();
      return std::make_shared< internal::transaction_guard >( parent->m_connection );
   }

   auto transaction::subtransaction() -> std::shared_ptr< transaction >
   {
      check_current_transaction();
      if( v_is_direct() ) {
         return std::make_shared< internal::top_level_subtransaction >( m_connection );
      }
      return std::make_shared< internal::nested_subtransaction >( m_connection );
   }

   auto transaction::pipeline() -> std::shared_ptr< pq::pipeline >
   {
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
   }  // namespace

   void transaction::commit_top_level()
   {
      if( !m_connection->is_open() ) {
         throw pq::connection_error( "connection closed before COMMIT" );
      }
      const auto end = m_connection->operation_deadline();
      std::unique_ptr< PGresult, decltype( &PQclear ) > result( nullptr, &PQclear );
      commit_outcome outcome;
      try {
         send( "COMMIT TRANSACTION" );
         result = m_connection->get_result( end );
         outcome = classify_commit( result.get() );
      }
      catch( ... ) {
         m_connection->invalidate();
         internal::log_dispatch( m_connection->log_handler(), &log::transaction ).invoke( &log::transaction_t::commit_outcome_unknown, *this );
         std::throw_with_nested( pq::transaction_outcome_unknown( "transaction outcome unknown after COMMIT" ) );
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
         internal::log_dispatch( m_connection->log_handler(), &log::transaction ).invoke( &log::transaction_t::commit_cleanup_failed, *this );
      }
      if( outcome == commit_outcome::rejected ) {
         internal::throw_sqlstate( result.get() );
      }
      if( outcome == commit_outcome::rolled_back ) {
         internal::log_dispatch( m_connection->log_handler(), &log::transaction ).invoke( &log::transaction_t::commit_rolled_back, *this );
         throw pq::commit_rolled_back( "COMMIT rolled back an aborted transaction" );
      }
   }

   void transaction::commit()
   {
      check_current_transaction();
      if( !v_is_direct() && m_connection->transaction_status() == transaction_status::active ) {
         throw std::logic_error( "cannot commit with pending results" );
      }
      try {
         v_commit();
      }
      catch( ... ) {
         v_reset();
         throw;
      }
      v_reset();
   }

   void transaction::execute_rollback( const char* statement, const internal::deadline end )
   {
      send( statement );
      static_cast< void >( get_result_impl( end ) );
   }

   void transaction::rollback_impl()
   {
      const auto end = m_connection->operation_deadline();
      if( v_is_direct() || m_connection->transaction_status() != transaction_status::active ) {
         v_rollback( end );
         return;
      }
      try {
         if( m_connection->pipeline_status() != pipeline_status::off ) {
            throw std::logic_error( "cannot drain an active pipeline during rollback" );
         }
         // Consume the entire response, including the final null separator.
         // A server error also needs draining before ROLLBACK can be sent.
         while( const auto result = m_connection->get_result( end ) ) {
            switch( PQresultStatus( result.get() ) ) {
               case PGRES_COPY_IN:
               case PGRES_COPY_OUT:
               case PGRES_COPY_BOTH:
                  throw std::logic_error( "cannot drain an active COPY during rollback" );
               default:
                  break;
            }
         }
         v_rollback( end );
      }
      catch( ... ) {
         m_connection->invalidate();
         throw;
      }
   }

   void transaction::rollback()
   {
      check_current_transaction();
      try {
         rollback_impl();
      }
      // LCOV_EXCL_START
      catch( ... ) {
         v_reset();
         throw;
      }
      // LCOV_EXCL_STOP
      v_reset();
   }

   void transaction::rollback_in_dtor() noexcept
   {
      try {
         check_current_transaction();
         rollback_impl();
      }
      catch( ... ) {
         // Never expose a transaction or savepoint whose rollback was skipped.
         m_connection->invalidate();
         internal::log_dispatch( m_connection->log_handler(), &log::transaction ).invoke( &log::transaction_t::destructor_rollback_failed, *this );
      }
      v_reset();
   }

}  // namespace tao::pq
