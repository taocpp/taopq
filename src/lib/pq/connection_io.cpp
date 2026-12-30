// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection.hpp>

#include <chrono>
#include <format>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/pipeline_status.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/socket_interest.hpp>

#include "internal/connection_receive.hpp"

namespace tao::pq
{
   using events = log::connection_t;

   // Check again just before calling libpq because the deadline can expire during send logging.
   void internal::check_submission( const deadline* end )
   {
      if( end && end->expired() ) {
         throw timeout_reached( "deadline expired before statement submission" );
      }
   }

   void connection::send_params( const internal::statement statement,
                                 const int n_params,
                                 const Oid types[],
                                 const char* const values[],
                                 const int lengths[],
                                 const int formats[] )
   {
      const auto state = current_command_state();
      if( !state.pipelined && state.pending() ) {
         throw std::logic_error( "cannot send a command with pending results" );
      }
      const auto logger = internal::connection_log( *this );
      internal::check_submission( statement.end );
      const auto sent = [ this ]( const int status ) {
         if( status != 0 ) {
            m_streaming_mode = false;
            if( m_pipeline ) {
               m_pipeline->command_sent();
            }
         }
         return status;
      };
      int result;
      if( statement.is_prepared ) {
         const auto send = [ & ] {
            internal::check_submission( statement.end );
            return sent( PQsendQueryPrepared( m_pgconn.get(), statement.value, n_params, values, lengths, formats, 0 ) );
         };
         result = logger.call( &events::send_query_prepared, *this, send, statement.value, n_params, values, lengths, formats );
      }
      else {
         const auto send = [ & ] {
            internal::check_submission( statement.end );
            return sent( PQsendQueryParams( m_pgconn.get(), statement.value, n_params, types, values, lengths, formats, 0 ) );
         };
         result = logger.call( &events::send_query, *this, send, statement.value, n_params, types, values, lengths, formats );
      }
      if( result == 0 ) {
         const auto* operation = statement.is_prepared ? "PQsendQueryPrepared()" : "PQsendQueryParams()";
         throw pq::connection_error( internal::libpq_error_message( operation, error_message_raw() ) );
      }
   }

   void connection::throw_timeout( const char* message )
   {
      internal::connection_log( *this ).invoke( &events::timeout, *this );
      invalidate();
      throw timeout_reached( message );
   }

   void connection::check_deadline( const internal::deadline end )
   {
      if( end.expired() ) {
         throw_timeout( "operation deadline expired" );
      }
   }

   void connection::wait( const bool wait_for_write, const internal::deadline end )
   {
      const auto remaining = [ end ]() -> std::pair< std::optional< std::chrono::milliseconds >, bool > {
         if( !end.timed ) {
            return { std::nullopt, false };
         }
         const auto interval = internal::remaining_poll_interval( std::chrono::steady_clock::now(), end.time );
         return { std::chrono::milliseconds( interval.milliseconds ), interval.capped };
      };
      const socket_interest interest{ .socket = socket(), .read = true, .write = wait_for_write };
      internal::connection_log( *this ).invoke( &events::wait, *this, interest, end.time );
      while( true ) {
         check_deadline( end );
         const auto logger = internal::connection_log( *this );
         if( logger.has_before( &events::poll ) ) {
            logger.before( &events::poll, *this, interest, remaining().first );
            check_deadline( end );
         }
         const auto [ timeout, capped ] = remaining();
         const auto status = [ & ] {
            const internal::callback_guard guard( *this );
            const internal::recursion_guard polling( m_polling, "recursive polling" );
            return m_poll( interest, timeout );
         }();
         if( status > poll::status::again ) {
            throw std::invalid_argument( "invalid poll callback status" );
         }
         logger.result( &events::poll, *this, interest, status );
         switch( status ) {
            case poll::status::timeout:
               if( capped && ( std::chrono::steady_clock::now() < end.time ) ) {
                  continue;
               }
               throw_timeout( "timeout reached" );

            case poll::status::readable:
               consume_input_impl();
               dispatch_notifications_impl( notification_delivery::automatic );
               return;

               // LCOV_EXCL_START
            case poll::status::writable:
               return;

            case poll::status::again:
               break;
               // LCOV_EXCL_STOP
         }
      }
   }

   auto connection::socket() const -> int
   {
      const auto fd = PQsocket( m_pgconn.get() );
      if( fd < 0 ) {
         throw pq::connection_error( "PQsocket(): unable to retrieve file descriptor" );
      }
      return fd;
   }

   auto connection::is_busy() const -> bool
   {
      check_protocol_access();
      return is_busy_impl();
   }

   auto connection::is_busy_impl() const -> bool
   {
      const auto result = internal::connection_log( *this ).call( &events::is_busy, *this, [ this ] {
         return receive( [ this ] { return PQisBusy( m_pgconn.get() ); } );
      } );
      return result != 0;
   }

   auto connection::try_flush() -> bool
   {
      check_protocol_access();
      return try_flush_impl();
   }

   auto connection::try_flush_impl( const PGresult* pending ) -> bool
   {
      if( !m_pgconn ) {
         throw_connection_error( "PQflush()", pending );
      }
      const auto result = internal::connection_log( *this ).call( &events::flush, *this, [ & ] {
         // A logging callback can trigger cleanup that closes the connection.
         if( !m_pgconn ) {
            throw_connection_error( "PQflush()", pending );
         }
         return PQflush( m_pgconn.get() );
      } );
      switch( result ) {
         case 0:
            return true;

         case 1:
            return false;

         default:
            throw_connection_error( "PQflush()", pending );
      }
   }

   void connection::consume_input()
   {
      check_protocol_access();
      consume_input_impl();
   }

   void connection::consume_input_impl( const PGresult* pending )
   {
      if( !m_pgconn ) {
         throw_connection_error( "PQconsumeInput()", pending );
      }
      try {
         const auto result = internal::connection_log( *this ).call( &events::consume_input, *this, [ this, pending ] {
            // A logging callback can trigger cleanup that closes the connection.
            if( !m_pgconn ) {
               throw_connection_error( "PQconsumeInput()", pending );
            }
            return receive( [ this ] { return PQconsumeInput( m_pgconn.get() ); } );
         } );
         if( result == 0 ) {
            throw_connection_error( "PQconsumeInput()", pending );
         }
      }
      catch( ... ) {
         // The event loop may be reading the remainder of a provisional response.
         if( m_partial_result ) {
            invalidate();
         }
         throw;
      }
   }

   namespace
   {
      // A server error may arrive before the end of its response. A subsequent
      // transport failure must not replace its SQLSTATE with a local error.
      void throw_server_error( const PGresult* result )
      {
         if( result && ( PQresultStatus( result ) == PGRES_FATAL_ERROR ) ) {
            const auto* state = PQresultErrorField( result, PG_DIAG_SQLSTATE );
            if( state && internal::is_valid_sqlstate( state ) ) {
               internal::throw_sqlstate( result );
            }
         }
      }
   }  // namespace

   [[noreturn]] void connection::throw_connection_error( const std::string_view operation, const PGresult* result )
   {
      try {
         throw_server_error( result ? result : m_partial_result.get() );
         const auto* message = m_pgconn ? error_message_raw() : "connection closed";
         throw pq::connection_error( internal::libpq_error_message( operation, message ) );
      }
      catch( ... ) {
         // Even failure to allocate the diagnostic must close the session.
         invalidate();
         throw;
      }
   }

   auto connection::read_native_result( const internal::deadline end ) -> internal::native_result
   {
      internal::native_result result;
      (void)read_native_result( result, &end );
      return result;
   }

   auto connection::read_native_result( internal::native_result& result, const internal::deadline* end ) -> bool
   {
      if( !end && is_busy_impl() ) {
         dispatch_notifications_impl( notification_delivery::automatic );
         return false;
      }
      const auto logger = internal::connection_log( *this );
      if( logger.has_before( &events::get_result ) ) {
         logger.before( &events::get_result, *this, end ? end->time : std::chrono::steady_clock::now() );
      }
      if( end ) {
         bool wait_for_write = true;
         while( is_busy_impl() ) {
            if( wait_for_write ) {
               wait_for_write = !try_flush_impl();
            }
            connection::wait( wait_for_write, *end );
         }
      }

      // PQnotifies can parse buffered input. Drain notifications while the current
      // result is ready, before PQgetResult can advance to the next pipeline command.
      const bool pipelined = ( pipeline_status() != pq::pipeline_status::off );
      if( pipelined ) {
         dispatch_notifications_impl( notification_delivery::automatic );
      }
      result = receive( [ this ] {
         return internal::native_result( PQgetResult( m_pgconn.get() ) );
      } );
      logger.result( &events::get_result, *this, result.get() );
      if( !pipelined ) {
         dispatch_notifications_impl( notification_delivery::automatic );
      }
      return true;
   }

   auto connection::require_first_result( const internal::deadline end, const char* missing ) -> internal::native_result
   {
      // A synchronous caller cannot resume an interrupted read.
      try {
         auto result = read_native_result( end );
         if( !result ) {
            throw pq::error( missing );
         }
         return result;
      }
      catch( ... ) {
         invalidate();
         throw;
      }
   }

   auto connection::complete_response( internal::native_result result, const internal::deadline end ) -> internal::native_result
   {
      (void)complete_response( result, &end );
      return result;
   }

   auto connection::complete_response( internal::native_result& result, const internal::deadline* end ) -> bool
   {
      try {
         internal::native_result extra;
         while( read_native_result( extra, end ) ) {
            if( !is_open() ) {
               throw_server_error( result.get() );
               throw_connection_error( "PQgetResult()", extra.get() );
            }
            if( !extra ) {
               return true;
            }
            // An implicit commit can fail after CommandComplete, e.g. on a deferred constraint.
            const auto status = PQresultStatus( result.get() );
            const auto extra_status = PQresultStatus( extra.get() );
            if( ( ( status != PGRES_COMMAND_OK ) && ( status != PGRES_TUPLES_OK ) ) || ( extra_status != PGRES_FATAL_ERROR ) ) {
               throw pq::error( std::format( "unexpected result status: {}", PQresStatus( extra_status ) ) );
            }
            result = std::move( extra );
         }
         return false;
      }
      catch( const pq::connection_error& ) {
         // During a synchronous wait the caller owns the provisional result.
         if( !m_pgconn ) {
            throw_server_error( result.get() );
         }
         invalidate();
         throw;
      }
      catch( ... ) {
         invalidate();
         throw;
      }
   }

   void connection::expect_response_end( const internal::deadline end )
   {
      if( const auto result = read_native_result( end ) ) {
         const auto status = PQresultStatus( result.get() );
         throw pq::error( std::format( "unexpected result status: {}", PQresStatus( status ) ) );
      }
   }

}  // namespace tao::pq
