// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/prepared_attempt.hpp>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/pipeline_status.hpp>
#include <tao/pq/prepared.hpp>
#include <tao/pq/transaction_status.hpp>

#include "internal/exclusive_operation.hpp"

namespace tao::pq
{
   using events = log::connection_t;

   void prepared::check_name( const std::string_view name )
   {
      internal::check_prepared_name( name );
   }

   void connection::check_prepared_command( const char* name ) const
   {
      check_protocol_access();
      if( *name == '\0' ) {
         throw std::invalid_argument( "empty prepared statement name" );
      }
      if( !is_open() ) {
         throw pq::connection_error( "connection closed before prepared statement command" );
      }
      if( pipeline_status() != pq::pipeline_status::off ) {
         throw std::logic_error( "cannot manage prepared statements in pipeline mode" );
      }
      if( effective_transaction_status() == pq::transaction_status::active ) {
         throw std::logic_error( "cannot manage prepared statements with pending results" );
      }
   }

   void connection::send_prepared_command( const prepared_command command, const char* name, const char* statement, const internal::deadline* end )
   {
      internal::check_submission( end );
      const auto logger = internal::connection_log( *this );
      std::string_view operation;
      int sent = 0;
      switch( command ) {
         case prepared_command::prepare:
            operation = "PQsendPrepare()";
            sent = logger.call( &events::send_prepare, *this, [ & ] {
               internal::check_submission( end );
               return PQsendPrepare( m_pgconn.get(), name, statement, 0, nullptr ); }, name, statement );
            break;
         case prepared_command::describe:
            operation = "PQsendDescribePrepared()";
            sent = logger.call( &events::send_describe_prepared, *this, [ & ] {
               internal::check_submission( end );
               return PQsendDescribePrepared( m_pgconn.get(), name ); }, name );
            break;
         case prepared_command::deallocate:
            operation = "PQsendClosePrepared()";
            sent = logger.call( &events::send_close_prepared, *this, [ & ] {
               internal::check_submission( end );
               return PQsendClosePrepared( m_pgconn.get(), name ); }, name );
            break;
      }
      if( sent == 0 ) {
         throw pq::connection_error( internal::libpq_error_message( operation, error_message_raw() ) );
      }
      m_streaming_mode = false;
   }

   auto connection::execute_prepared_command( const prepared_command command, const char* name, const char* statement ) -> internal::native_result
   {
      check_prepared_command( name );
      const auto end = operation_deadline();
      send_prepared_command( command, name, statement, &end );
      auto result = complete_response( require_first_result( end, "missing prepared statement response" ), end );
      if( PQresultStatus( result.get() ) != PGRES_COMMAND_OK ) {
         internal::throw_sqlstate( result.get() );
      }
      return result;
   }

   namespace internal
   {
      class prepared_operation final
      {
         exclusive_operation m_access;
         std::shared_ptr< transaction > m_transaction;
         native_result m_result;
         bool m_write = true;

         void reset() noexcept
         {
            m_result.reset();
            const auto cleanup = m_access.release();
            m_transaction.reset();
         }

         void abandon() noexcept
         {
            m_access.get().invalidate();
            reset();
         }

         auto advance() -> bool
         {
            auto& c = m_access.get();
            if( !m_result ) {
               if( !c.read_native_result( m_result, nullptr ) ) {
                  return false;
               }
               if( !m_result ) {
                  throw pq::error( "missing prepared statement response" );
               }
               const auto status = PQresultStatus( m_result.get() );
               if( ( status != PGRES_COMMAND_OK ) && ( status != PGRES_FATAL_ERROR ) ) {
                  throw pq::error( "unexpected prepared statement response" );
               }
            }
            return c.complete_response( m_result, nullptr );
         }

      public:
         explicit prepared_operation( const std::shared_ptr< connection >& c )
            : m_transaction( c->m_current_query ? c->m_current_query->retain_transaction() : nullptr )
         {
            m_access.acquire( c, connection::exclusive_operation_kind::prepared_statement );
         }

         ~prepared_operation()
         {
            if( m_access.active() ) {
               abandon();
            }
         }

         prepared_operation( const prepared_operation& ) = delete;
         prepared_operation( prepared_operation&& ) = delete;
         void operator=( const prepared_operation& ) = delete;
         void operator=( prepared_operation&& ) = delete;

         static auto active( const std::unique_ptr< prepared_operation >& op ) -> prepared_operation&
         {
            if( !op || !op->m_access.active() ) {
               throw std::logic_error( "inactive prepared statement attempt" );
            }
            return *op;
         }

         [[nodiscard]] auto interest() const -> socket_interest
         {
            return { m_access.get().socket(), true, m_write };
         }

         auto poll() -> native_result
         {
            const auto guard = m_access.guard_poll( "prepared statement poll during callback", "recursive prepared statement poll" );
            auto& c = m_access.get();
            try {
               if( !c.is_open() ) {
                  throw connection_error( "connection closed during prepared statement command" );
               }
               if( m_write ) {
                  m_write = !c.try_flush_impl( m_result.get() );
               }
               if( !advance() ) {
                  c.consume_input_impl( m_result.get() );
                  if( !advance() ) {
                     return {};
                  }
               }
            }
            catch( ... ) {
               abandon();
               throw;
            }

            // A server error with a complete response leaves the protocol synchronized.
            auto result = std::move( m_result );
            reset();
            if( PQresultStatus( result.get() ) != PGRES_COMMAND_OK ) {
               throw_sqlstate( result.get() );
            }
            return result;
         }
      };
   }  // namespace internal

   auto connection::start_prepared_command( const prepared_command command, const char* name, const char* statement ) -> std::unique_ptr< internal::prepared_operation >
   {
      check_prepared_command( name );
      auto op = std::make_unique< internal::prepared_operation >( shared_from_this() );
      send_prepared_command( command, name, statement );
      return op;
   }

   prepare_attempt::prepare_attempt( connection& c, prepared id, const char* statement )
      : m_id( std::move( id ) ),
        m_operation( c.start_prepared_command( connection::prepared_command::prepare, m_id.name().c_str(), statement ) )
   {}

   prepare_attempt::prepare_attempt( prepare_attempt&& ) noexcept = default;

   auto prepare_attempt::operator=( prepare_attempt&& ) noexcept -> prepare_attempt& = default;

   prepare_attempt::~prepare_attempt() = default;

   auto prepare_attempt::interest() const -> socket_interest
   {
      return internal::prepared_operation::active( m_operation ).interest();
   }

   auto prepare_attempt::poll() -> std::optional< prepared >
   {
      if( internal::prepared_operation::active( m_operation ).poll() ) {
         return std::move( m_id );
      }
      return std::nullopt;
   }

   describe_attempt::describe_attempt( connection& c, const char* name )
      : m_operation( c.start_prepared_command( connection::prepared_command::describe, name ) )
   {}

   describe_attempt::describe_attempt( describe_attempt&& ) noexcept = default;

   auto describe_attempt::operator=( describe_attempt&& ) noexcept -> describe_attempt& = default;

   describe_attempt::~describe_attempt() = default;

   auto describe_attempt::interest() const -> socket_interest
   {
      return internal::prepared_operation::active( m_operation ).interest();
   }

   auto describe_attempt::poll() -> std::optional< result >
   {
      if( auto response = internal::prepared_operation::active( m_operation ).poll() ) {
         return pq::result( std::move( response ) );
      }
      return std::nullopt;
   }

   deallocate_attempt::deallocate_attempt( connection& c, const char* name )
      : m_operation( c.start_prepared_command( connection::prepared_command::deallocate, name ) )
   {}

   deallocate_attempt::deallocate_attempt( deallocate_attempt&& ) noexcept = default;

   auto deallocate_attempt::operator=( deallocate_attempt&& ) noexcept -> deallocate_attempt& = default;

   deallocate_attempt::~deallocate_attempt() = default;

   auto deallocate_attempt::interest() const -> socket_interest
   {
      return internal::prepared_operation::active( m_operation ).interest();
   }

   auto deallocate_attempt::poll() -> bool
   {
      return internal::prepared_operation::active( m_operation ).poll() != nullptr;
   }

}  // namespace tao::pq
