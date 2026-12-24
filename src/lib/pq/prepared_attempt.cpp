// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/prepared_attempt.hpp>

#include <cctype>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/pipeline_status.hpp>
#include <tao/pq/prepared.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   using events = log::connection_t;

   namespace internal
   {
      namespace
      {
         [[nodiscard]] constexpr auto is_identifier( const std::string_view value ) noexcept -> bool
         {
            return !value.empty() && ( std::isdigit( static_cast< unsigned char >( value[ 0 ] ) ) == 0 ) && ( value.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_" ) == std::string_view::npos );
         }

      }  // namespace

   }  // namespace internal

   void prepared::check_name( const std::string_view name )
   {
      if( !internal::is_identifier( name ) ) {
         throw std::invalid_argument( "invalid prepared statement name" );
      }
   }

   void connection::check_prepared_command( const prepared& id ) const
   {
      check_not_dispatching();
      if( id.name().empty() ) {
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

   void connection::send_prepared_command( const prepared_command command, const prepared& id, const char* statement, const internal::deadline* end )
   {
      internal::check_submission( end );
      const auto logger = internal::connection_log( m_log );
      const auto* name = id.name().c_str();
      int sent = 0;
      switch( command ) {
         case prepared_command::prepare:
            sent = logger.call( &events::send_prepare, *this, [ & ] {
               internal::check_submission( end );
               return PQsendPrepare( m_pgconn.get(), name, statement, 0, nullptr ); }, name, statement );
            break;
         case prepared_command::describe:
            sent = logger.call( &events::send_describe_prepared, *this, [ & ] {
               internal::check_submission( end );
               return PQsendDescribePrepared( m_pgconn.get(), name ); }, name );
            break;
         case prepared_command::deallocate:
            sent = logger.call( &events::send_close_prepared, *this, [ & ] {
               internal::check_submission( end );
               return PQsendClosePrepared( m_pgconn.get(), name ); }, name );
            break;
      }
      if( sent == 0 ) {
         throw pq::connection_error( error_message_raw() );
      }
      m_streaming_mode = false;
   }

   auto connection::execute_prepared_command( const prepared_command command, const prepared& id, const char* statement ) -> std::unique_ptr< PGresult, decltype( &PQclear ) >
   {
      check_prepared_command( id );
      const auto keep_alive = shared_from_this();
      const auto end = operation_deadline();
      send_prepared_command( command, id, statement, &end );
      auto result = get_synchronous_result( end, "missing prepared statement response" );
      finish_response( result, end );
      if( PQresultStatus( result.get() ) != PGRES_COMMAND_OK ) {
         internal::throw_sqlstate( result.get() );
      }
      return result;
   }

   namespace internal
   {
      class prepared_operation final
      {
         using native_result = std::unique_ptr< PGresult, decltype( &PQclear ) >;

         std::shared_ptr< connection > m_connection;
         std::shared_ptr< transaction_base > m_transaction;
         prepared m_id;
         native_result m_result{ nullptr, &PQclear };
         bool m_write = true;

         void reset() noexcept
         {
            const nonblocking_guard cleanup( m_connection );
            m_result.reset();
            m_connection->m_operation_active = false;
            m_transaction.reset();
            m_connection.reset();
         }

         auto advance() -> bool
         {
            if( !m_result ) {
               if( !m_connection->read_result( m_result, nullptr ) ) {
                  return false;
               }
               if( !m_result ) {
                  throw pq::error( "missing prepared statement response" );
               }
               const auto status = PQresultStatus( m_result.get() );
               if( status != PGRES_COMMAND_OK && status != PGRES_FATAL_ERROR ) {
                  throw pq::error( "unexpected prepared statement response" );
               }
            }
            return m_connection->advance_response( m_result, nullptr );
         }

      public:
         prepared_operation( const std::shared_ptr< connection >& c, prepared id )
            : m_connection( c ),
              m_transaction( c->m_current_transaction ? c->m_current_transaction->shared_from_this() : nullptr ),
              m_id( std::move( id ) )
         {
            c->m_operation_active = true;
         }

         ~prepared_operation()
         {
            if( m_connection ) {
               m_connection->invalidate();
               reset();
            }
         }

         prepared_operation( const prepared_operation& ) = delete;
         prepared_operation( prepared_operation&& ) = delete;
         void operator=( const prepared_operation& ) = delete;
         void operator=( prepared_operation&& ) = delete;

         static auto active( const std::shared_ptr< prepared_operation >& op ) -> prepared_operation&
         {
            if( !op || !op->m_connection ) {
               throw std::logic_error( "inactive prepared statement attempt" );
            }
            return *op;
         }

         [[nodiscard]] auto interest() const -> socket_interest
         {
            return { m_connection->socket(), true, m_write };
         }

         [[nodiscard]] auto id() noexcept -> prepared&
         {
            return m_id;
         }

         auto poll() -> native_result
         {
            const auto c = m_connection;
            if( c->m_dispatching ) {
               throw std::logic_error( "prepared statement poll during callback" );
            }
            // Releasing the last transaction owner must never block this poll.
            const nonblocking_guard cleanup( c );
            const recursion_guard guard( c->m_nonblocking_read, "recursive prepared statement poll" );
            try {
               if( !c->is_open() ) {
                  throw connection_error( "connection closed during prepared statement command" );
               }
               if( m_write ) {
                  m_write = c->flush_impl( m_result.get() );
               }
               if( !advance() ) {
                  c->consume_input_impl( m_result.get() );
                  if( !advance() ) {
                     return { nullptr, &PQclear };
                  }
               }
            }
            catch( ... ) {
               c->invalidate();
               reset();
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

   auto connection::start_prepared_command( const prepared_command command, prepared id, const char* statement ) -> std::shared_ptr< internal::prepared_operation >
   {
      check_prepared_command( id );
      const auto c = shared_from_this();
      const internal::nonblocking_guard cleanup( c );
      auto op = std::make_shared< internal::prepared_operation >( c, std::move( id ) );
      send_prepared_command( command, op->id(), statement );
      return op;
   }

   auto prepare_attempt::interest() const -> socket_interest
   {
      return internal::prepared_operation::active( m_operation ).interest();
   }

   auto prepare_attempt::poll() -> std::optional< prepared >
   {
      // Pin the operation across callbacks that move or destroy the public attempt.
      const auto op = m_operation;
      if( internal::prepared_operation::active( op ).poll() ) {
         return std::move( op->id() );
      }
      return std::nullopt;
   }

   auto describe_attempt::interest() const -> socket_interest
   {
      return internal::prepared_operation::active( m_operation ).interest();
   }

   auto describe_attempt::poll() -> std::optional< result >
   {
      const auto op = m_operation;
      if( auto response = internal::prepared_operation::active( op ).poll() ) {
         return pq::result( response.release() );
      }
      return std::nullopt;
   }

   auto deallocate_attempt::interest() const -> socket_interest
   {
      return internal::prepared_operation::active( m_operation ).interest();
   }

   auto deallocate_attempt::poll() -> bool
   {
      const auto op = m_operation;
      return internal::prepared_operation::active( op ).poll() != nullptr;
   }

}  // namespace tao::pq
