// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/prepared_attempt.hpp>

#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/recursion_guard.hpp>

namespace tao::pq
{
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

         [[nodiscard]] auto socket() const -> int
         {
            return m_connection->socket();
         }

         [[nodiscard]] auto wait_for_write() const noexcept -> bool
         {
            return m_write;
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
            const recursion_guard guard( c->m_nonblocking_read, "recursive prepared statement poll" );
            try {
               if( !c->is_open() ) {
                  throw connection_error( "connection closed during prepared statement command" );
               }
               if( m_write ) {
                  m_write = c->flush_impl();
               }
               if( !advance() ) {
                  c->consume_input_impl();
                  if( !advance() ) {
                     return { nullptr, &PQclear };
                  }
               }
               // libpq can report a failed connection through a fatal result.
               if( !c->is_open() ) {
                  if( PQresultStatus( m_result.get() ) == PGRES_FATAL_ERROR ) {
                     throw_sqlstate( m_result.get() );
                  }
                  throw connection_error( "connection lost during prepared statement command" );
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
      if( transaction_status() == pq::transaction_status::active || m_partial_result ) {
         throw pq::connection_error( "cannot manage prepared statements with pending results" );
      }
      auto op = std::make_shared< internal::prepared_operation >( shared_from_this(), std::move( id ) );
      send_prepared_command( command, op->id(), statement );
      return op;
   }

   auto prepare_attempt::socket() const -> int
   {
      return internal::prepared_operation::active( m_operation ).socket();
   }

   auto prepare_attempt::wait_for_write() const -> bool
   {
      return internal::prepared_operation::active( m_operation ).wait_for_write();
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

   auto describe_attempt::socket() const -> int
   {
      return internal::prepared_operation::active( m_operation ).socket();
   }

   auto describe_attempt::wait_for_write() const -> bool
   {
      return internal::prepared_operation::active( m_operation ).wait_for_write();
   }

   auto describe_attempt::poll() -> std::optional< result >
   {
      const auto op = m_operation;
      if( auto response = internal::prepared_operation::active( op ).poll() ) {
         return pq::result( response.release() );
      }
      return std::nullopt;
   }

   auto deallocate_attempt::socket() const -> int
   {
      return internal::prepared_operation::active( m_operation ).socket();
   }

   auto deallocate_attempt::wait_for_write() const -> bool
   {
      return internal::prepared_operation::active( m_operation ).wait_for_write();
   }

   auto deallocate_attempt::poll() -> bool
   {
      const auto op = m_operation;
      return internal::prepared_operation::active( op ).poll() != nullptr;
   }

}  // namespace tao::pq
