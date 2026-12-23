// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <format>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/access_mode.hpp>
#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/connection_parameters.hpp>
#include <tao/pq/connection_status.hpp>
#include <tao/pq/error_context_visibility.hpp>
#include <tao/pq/error_verbosity.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/isolation_level.hpp>
#include <tao/pq/notice.hpp>
#include <tao/pq/notification.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   namespace internal
   {
      callback_guard::callback_guard( const connection& c ) noexcept
         : m_active( c.m_dispatching ),
           m_previous( std::exchange( m_active, true ) )
      {}

      nonblocking_guard::nonblocking_guard( const std::shared_ptr< connection >& c ) noexcept
         : m_connection( c ),
           m_previous( c && std::exchange( c->m_nonblocking_cleanup, true ) )
      {}

      nonblocking_guard::~nonblocking_guard()
      {
         if( m_connection ) {
            m_connection->m_nonblocking_cleanup = m_previous;
         }
      }

      class transaction_base
         : public transaction
      {
      protected:
         explicit transaction_base( const std::shared_ptr< pq::connection >& connection )
            : transaction( connection )
         {
            if( current_transaction() != nullptr ) {
               throw std::logic_error( "invalid transaction order" );
            }
            current_transaction() = this;
         }

         ~transaction_base() override
         {
            if( m_connection ) {
               current_transaction() = nullptr;
            }
         }

         void v_reset() noexcept final
         {
            current_transaction() = nullptr;
            m_connection.reset();
         }

      public:
         transaction_base( const transaction_base& ) = delete;
         transaction_base( transaction_base&& ) = delete;
         void operator=( const transaction_base& ) = delete;
         void operator=( transaction_base&& ) = delete;
      };

      class autocommit_transaction final
         : public transaction_base
      {
      public:
         explicit autocommit_transaction( const std::shared_ptr< pq::connection >& connection )
            : transaction_base( connection )
         {}

         ~autocommit_transaction() override
         {
            if( m_connection && m_pending_result ) {
               m_connection->invalidate();
            }
         }

         autocommit_transaction( const autocommit_transaction& ) = delete;
         autocommit_transaction( autocommit_transaction&& ) = delete;
         void operator=( const autocommit_transaction& ) = delete;
         void operator=( autocommit_transaction&& ) = delete;

      private:
         [[nodiscard]] auto v_is_direct() const noexcept -> bool override
         {
            return true;
         }

         void v_commit() override
         {}

         void v_rollback( const internal::deadline /*unused*/ ) override
         {}
      };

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

      }  // namespace

      class top_level_transaction final
         : public transaction_base
      {
      public:
         top_level_transaction( const std::shared_ptr< pq::connection >& connection, const isolation_level il, const access_mode am, std::string& statement )
            : transaction_base( connection )
         {
            check_start( transaction_status::idle );
            statement = std::format( "START TRANSACTION{}{}", isolation_level_extension( il ), access_mode_extension( am ) );
         }

         ~top_level_transaction() override
         {
            if( m_connection && m_connection->attempt_rollback() ) {
               rollback_in_dtor();
            }
         }

         top_level_transaction( const top_level_transaction& ) = delete;
         top_level_transaction( top_level_transaction&& ) = delete;
         void operator=( const top_level_transaction& ) = delete;
         void operator=( top_level_transaction&& ) = delete;

      private:
         [[nodiscard]] auto v_is_direct() const noexcept -> bool override
         {
            return false;
         }

         void v_commit() override
         {
            commit_top_level();
         }

         void v_rollback( const internal::deadline end ) override
         {
            execute_control( "ROLLBACK TRANSACTION", end, transaction_status::idle );
         }
      };

      namespace
      {
         [[nodiscard]] constexpr auto is_identifier( const std::string_view value ) noexcept -> bool
         {
            return !value.empty() && ( std::isdigit( static_cast< unsigned char >( value[ 0 ] ) ) == 0 ) && ( value.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_" ) == std::string_view::npos );
         }

      }  // namespace

   }  // namespace internal

   namespace
   {
      using events = log::connection_t;

      // PGresults inherit libpq's callback and argument, even when copied or
      // retained past a pool checkout. Never put a borrowed pointer in either.
      // Only the synchronous libpq call has access to this thread's buffer.
      class notice_capture final
      {
         static inline thread_local notice_capture* active = nullptr;

         PGconn* const m_conn;
         const PQnoticeReceiver m_previous;
         notice_capture* const m_outer;
         std::vector< notice >& m_pending;
         std::exception_ptr& m_failure;

         static void capture( void*, const PGresult* result ) noexcept
         {
            if( !active ) {
               // A native result operation outside the original libpq call.
               std::fputs( PQresultErrorMessage( result ), stderr );
               return;
            }
            try {
               notice n;
               n.message = PQresultErrorMessage( result );
               if( const auto* state = PQresultErrorField( result, PG_DIAG_SQLSTATE ) ) {
                  n.sqlstate = state;
               }
               n.diagnostics = internal::extract_diagnostics( result );
               active->m_pending.push_back( std::move( n ) );
            }
            catch( ... ) {
               if( !active->m_failure ) {
                  active->m_failure = std::current_exception();
               }
            }
         }

      public:
         notice_capture( PGconn* conn, std::vector< notice >& pending, std::exception_ptr& failure ) noexcept
            : m_conn( conn ),
              m_previous( PQsetNoticeReceiver( conn, capture, nullptr ) ),
              m_outer( std::exchange( active, this ) ),
              m_pending( pending ),
              m_failure( failure )
         {}

         ~notice_capture()
         {
            active = m_outer;
            PQsetNoticeReceiver( m_conn, m_previous, nullptr );
         }

         notice_capture( const notice_capture& ) = delete;
         notice_capture( notice_capture&& ) = delete;
         void operator=( const notice_capture& ) = delete;
         void operator=( notice_capture&& ) = delete;
      };
   }  // namespace

   template< typename F >
   auto connection::receive( F read ) const
   {
      if( !m_pgconn || ( !m_notice_handler && !( m_log && m_log->connection.notice ) ) ) {
         return read();
      }
      // A raw receiver has its own opaque argument which libpq cannot return.
      if( PQsetNoticeReceiver( m_pgconn.get(), nullptr, nullptr ) != m_default_receiver ) {
         return read();
      }
      std::vector< notice > pending;
      auto result = [ & ] {
         const notice_capture capture( m_pgconn.get(), pending, m_notice_exception );
         return read();
      }();
      if( !pending.empty() ) {
         dispatch_notices( pending );
         if( !m_pgconn ) {
            throw pq::connection_error( "connection closed during notice delivery" );
         }
      }
      return result;
   }

   void connection::dispatch_notices( const std::span< const pq::notice > notices ) const noexcept
   {
      // Explicit notification reads already hold the same guard.
      const internal::callback_guard guard( *this );
      for( const auto& n : notices ) {
         if( !m_pgconn ) {
            break;
         }
         const auto handler = notice_handler();
         if( m_log && m_log->connection.notice ) {
            internal::connection_log( m_log ).invoke( &events::notice, *this, n );
         }
         else if( !handler ) {
            // A preceding callback reset the last listener for this batch.
            std::fputs( n.message.c_str(), stderr );
         }
         if( handler && m_pgconn ) {
            try {
               ( *handler )( n );
            }
            catch( ... ) {
               if( !m_notice_exception ) {
                  m_notice_exception = std::current_exception();
               }
            }
         }
      }
   }

   void connection::set_notice_handler( notice_callback handler )
   {
      if( handler ) {
         m_notice_handler = std::make_shared< const notice_callback >( std::move( handler ) );
      }
      else {
         reset_notice_handler();
      }
   }

   auto connection::escape_identifier( const std::string_view identifier ) const -> std::unique_ptr< char, decltype( &PQfreemem ) >
   {
      check_not_dispatching();
      if( !is_open() ) {
         throw connection_error( "cannot quote identifier on a closed connection" );
      }
      std::unique_ptr< char, decltype( &PQfreemem ) > buffer( PQescapeIdentifier( m_pgconn.get(), identifier.data(), identifier.size() ), &PQfreemem );
      if( !buffer ) {
         throw pq::error( error_message() );
      }
      return buffer;
   }

   auto connection::quote_identifier_impl( const std::span< const std::string_view > identifiers ) const -> std::string
   {
      std::string result;
      for( const auto identifier : identifiers ) {
         if( !result.empty() ) {
            result += '.';
         }
         result += escape_identifier( identifier ).get();
      }
      return result;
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

   void prepared::check_name( const std::string_view name )
   {
      if( !internal::is_identifier( name ) ) {
         throw std::invalid_argument( "invalid prepared statement name" );
      }
   }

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
      if( pipeline_status() == pq::pipeline_status::off && effective_transaction_status() == pq::transaction_status::active ) {
         throw pq::connection_error( "cannot send a command with pending results" );
      }
      const auto logger = internal::connection_log( m_log );
      internal::check_submission( statement.end );
      const auto sent = [ this ]( const int status ) {
         if( status != 0 ) {
            m_streaming_mode = false;
            if( m_pipeline ) {
               ++m_pipeline->pending;
               m_pipeline->needs_sync = true;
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
         throw pq::connection_error( error_message() );  // LCOV_EXCL_LINE
      }
   }

   void connection::throw_timeout( const char* message )
   {
      internal::connection_log( m_log ).invoke( &events::timeout, *this );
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
      const auto remaining = [ end ] {
         if( !end.timed ) {
            return internal::poll_interval{ -1, false };
         }
         return internal::remaining_poll_interval( std::chrono::steady_clock::now(), end.time );
      };
      internal::connection_log( m_log ).invoke( &events::wait, *this, wait_for_write, end.time );
      while( true ) {
         check_deadline( end );
         const auto so = socket();
         const auto logger = internal::connection_log( m_log );
         if( m_log ) {
            logger.before( &events::poll, *this, so, wait_for_write, remaining().milliseconds );
            check_deadline( end );
         }
         const auto interval = remaining();
         const auto status = [ & ] {
            const internal::callback_guard guard( *this );
            const internal::recursion_guard polling( m_polling, "recursive polling" );
            return m_poll( so, wait_for_write, interval.milliseconds );
         }();
         if( status > poll::status::again ) {
            throw std::invalid_argument( "invalid poll callback status" );
         }
         logger.result( &events::poll, *this, so, status );
         switch( status ) {
            case poll::status::timeout:
               if( interval.capped && std::chrono::steady_clock::now() < end.time ) {
                  continue;
               }
               throw_timeout( "timeout reached" );

            case poll::status::readable:
               consume_input();
               dispatch_notifications( notification_delivery::automatic );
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

   void connection::close()
   {
      if( m_dispatching ) {
         throw std::logic_error( "connection operation during callback" );
      }
      const auto keep_alive = weak_from_this().lock();
      invalidate();
   }

   void connection::invalidate() noexcept
   {
      if( m_pgconn ) {
         m_partial_result.reset();
         m_pipeline.reset();
         m_pgconn.reset();
         internal::connection_log( m_log ).invoke( &events::invalidated, *this );
      }
   }

   namespace
   {
      // A server error may arrive before the end of its response. A subsequent
      // transport failure must not replace its SQLSTATE with a local error.
      void throw_server_error( const PGresult* result )
      {
         if( result && PQresultStatus( result ) == PGRES_FATAL_ERROR ) {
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
         const auto* message = m_pgconn ? error_message() : "connection closed";
         throw pq::connection_error( std::format( "{} failed: {}", operation, message && *message ? message : "no diagnostic available" ) );
      }
      catch( ... ) {
         // Even failure to allocate the diagnostic must close the session.
         invalidate();
         throw;
      }
   }

   auto connection::get_result( const internal::deadline end ) -> std::unique_ptr< PGresult, decltype( &PQclear ) >
   {
      std::unique_ptr< PGresult, decltype( &PQclear ) > result( nullptr, &PQclear );
      (void)read_result( result, &end );
      return result;
   }

   auto connection::read_result( std::unique_ptr< PGresult, decltype( &PQclear ) >& result, const internal::deadline* end ) -> bool
   {
      if( !end && is_busy_impl() ) {
         dispatch_notifications( notification_delivery::automatic );
         return false;
      }
      const auto logger = internal::connection_log( m_log );
      logger.before( &events::get_result, *this, end ? end->time : std::chrono::steady_clock::now() );
      if( end ) {
         bool wait_for_write = true;
         while( is_busy() ) {
            if( wait_for_write ) {
               wait_for_write = flush();
            }
            connection::wait( wait_for_write, *end );
         }
      }

      // PQnotifies can parse buffered input. Drain notifications while the current
      // result is ready, before PQgetResult can advance to the next pipeline command.
      const bool pipelined = pipeline_status() != pq::pipeline_status::off;
      if( pipelined ) {
         dispatch_notifications( notification_delivery::automatic );
      }
      result = receive( [ this ] {
         return std::unique_ptr< PGresult, decltype( &PQclear ) >( PQgetResult( m_pgconn.get() ), &PQclear );
      } );
      logger.result( &events::get_result, *this, result.get() );
      if( !pipelined ) {
         dispatch_notifications( notification_delivery::automatic );
      }
      return true;
   }

   auto connection::get_synchronous_result( const internal::deadline end, const char* missing ) -> std::unique_ptr< PGresult, decltype( &PQclear ) >
   {
      // A synchronous caller cannot resume an interrupted read.
      try {
         auto result = get_result( end );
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

   auto connection::start_copy( const result_status expected, const internal::deadline end ) -> std::unique_ptr< PGresult, decltype( &PQclear ) >
   {
      std::unique_ptr< PGresult, decltype( &PQclear ) > result( nullptr, &PQclear );
      try {
         result = get_result( end );
         if( !result ) {
            throw pq::error( "missing COPY response" );
         }
         const auto status = static_cast< result_status >( PQresultStatus( result.get() ) );
         if( status == expected ) {
            return result;
         }
         if( status == result_status::copy_in ) {
            result = finish_copy( copy_end::abort, end );
         }
         else if( status == result_status::copy_out ) {
            static_cast< void >( finish_copy( copy_end::cancel, end ) );
         }
         else {
            finish_response( result, end );
         }
      }
      catch( ... ) {
         // Construction failed before a COPY destructor could take over cleanup.
         invalidate();
         throw;
      }

      switch( PQresultStatus( result.get() ) ) {
         case PGRES_COPY_OUT:
            throw pq::error( "unexpected COPY TO statement" );
         case PGRES_COMMAND_OK:
         case PGRES_TUPLES_OK:
            throw pq::error( expected == result_status::copy_in ? "expected COPY FROM statement" : "expected COPY TO statement" );
         case PGRES_EMPTY_QUERY:
            throw pq::error( "unexpected empty query" );
         default:
            internal::throw_sqlstate( result.get() );
      }
   }

   auto connection::finish_copy( const copy_end action, const internal::deadline end ) -> std::unique_ptr< PGresult, decltype( &PQclear ) >
   {
      if( is_idle() ) {
         throw pq::error( "COPY already ended" );
      }
      try {
         // Destructors can reach this path without an explicit reader or writer operation.
         check_not_dispatching();
         if( !m_pgconn ) {
            throw pq::connection_error( "connection closed during COPY" );
         }
         check_deadline( end );
         switch( action ) {
            case copy_end::cancel:
               cancel();
               [[fallthrough]];
            case copy_end::drain:
               clear_copy_data( end );
               break;
            case copy_end::read:
               break;
            case copy_end::commit:
               put_copy_end( end );
               break;
            case copy_end::abort:
               put_copy_end( end, "COPY FROM aborted" );
               break;
         }

         auto result = get_result( end );
         if( !result || ( PQresultStatus( result.get() ) != PGRES_COMMAND_OK && PQresultStatus( result.get() ) != PGRES_FATAL_ERROR ) ) {
            throw pq::error( "missing or unexpected COPY result" );
         }
         finish_response( result, end );
         return result;
      }
      catch( ... ) {
         // Only a fully consumed response leaves the connection safe to reuse.
         invalidate();
         throw;
      }
   }

   void connection::finish_response( std::unique_ptr< PGresult, decltype( &PQclear ) >& result, const internal::deadline end )
   {
      (void)advance_response( result, &end );
   }

   auto connection::advance_response( std::unique_ptr< PGresult, decltype( &PQclear ) >& result, const internal::deadline* end ) -> bool
   {
      try {
         std::unique_ptr< PGresult, decltype( &PQclear ) > extra( nullptr, &PQclear );
         while( read_result( extra, end ) ) {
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
            if( ( status != PGRES_COMMAND_OK && status != PGRES_TUPLES_OK ) || extra_status != PGRES_FATAL_ERROR ) {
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

   void connection::consume_empty_result( const internal::deadline end )
   {
      if( const auto result = connection::get_result( end ) ) {
         const auto status = PQresultStatus( result.get() );
         throw pq::error( std::format( "unexpected result status: {}", PQresStatus( status ) ) );
      }
   }

   auto connection::try_get_copy_data( copy_buffer& buffer, const internal::deadline* end ) -> std::optional< std::size_t >
   {
      const auto read_data = [ & ] {
#ifdef __cpp_lib_out_ptr
         return PQgetCopyData( m_pgconn.get(), std::out_ptr( buffer ), 1 );
#else
         char* ptr = nullptr;
         const auto size = PQgetCopyData( m_pgconn.get(), &ptr, 1 );
         buffer.reset( ptr );
         return size;
#endif
      };
      const auto result = internal::connection_log( m_log ).call( &events::get_copy_data, *this, [ & ] {
         if( end ) {
            check_deadline( *end );
         }
         return receive( read_data );
      } );
      if( result > 0 ) {
         return static_cast< std::size_t >( result );
      }
      switch( result ) {
         case 0:
            return std::nullopt;

         case -1:
            return 0;

            // LCOV_EXCL_START
         case -2:
            throw pq::error( std::format( "PQgetCopyData() failed: {}", error_message() ) );

         default:
            std::unreachable();
            // LCOV_EXCL_STOP
      }
   }

   auto connection::get_copy_data( copy_buffer& buffer, const internal::deadline end ) -> std::size_t
   {
      while( true ) {
         check_deadline( end );
         if( const auto size = try_get_copy_data( buffer, &end ) ) {
            return *size;
         }
         wait( false, end );
      }
   }

   auto connection::try_put_copy_data( const std::string_view data, const internal::deadline* end ) -> bool
   {
      static_assert( std::in_range< int >( copy_chunk_size ) );
      const auto write_data = [ & ] { return PQputCopyData( m_pgconn.get(), data.data(), static_cast< int >( data.size() ) ); };
      const auto result = internal::connection_log( m_log ).call( &events::put_copy_data, *this, [ & ] {
         if( end ) {
            check_deadline( *end );
         }
         return receive( write_data ); }, data.size() );
      if( result < 0 ) {
         throw pq::error( std::format( "PQputCopyData() failed: {}", error_message() ) );
      }
      return result == 1;
   }

   void connection::put_copy_data( std::string_view data, const internal::deadline end )
   {
      check_deadline( end );
      while( !data.empty() ) {
         const auto chunk = data.substr( 0, copy_chunk_size );
         if( try_put_copy_data( chunk, &end ) ) {
            data.remove_prefix( chunk.size() );
         }
         else {
            wait( true, end );
         }
         check_deadline( end );
      }
   }

   auto connection::try_put_copy_end( const char* error_message, const internal::deadline* end ) -> bool
   {
      const auto end_copy = [ & ] { return PQputCopyEnd( m_pgconn.get(), error_message ); };
      const auto result = internal::connection_log( m_log ).call( &events::put_copy_end, *this, [ & ] {
         if( end ) {
            check_deadline( *end );
         }
         return receive( end_copy ); }, error_message != nullptr );
      if( result < 0 ) {
         throw pq::error( std::format( "PQputCopyEnd() failed: {}", connection::error_message() ) );
      }
      return result == 1;
   }

   void connection::put_copy_end( const internal::deadline end, const char* error_message )
   {
      while( !try_put_copy_end( error_message, &end ) ) {
         wait( true, end );
      }
   }

   void connection::clear_copy_data( const internal::deadline end )
   {
      copy_buffer buffer( nullptr, &PQfreemem );
      while( connection::get_copy_data( buffer, end ) > 0 ) {
         // The next read releases the previous buffer.
      }
   }

   auto connection::connect( const connection_parameters& parameters, decltype( &PQconnectdbParams ) open_connection ) -> PGconn*
   {
      std::vector< const char* > keywords;
      std::vector< const char* > values;
      keywords.reserve( parameters.size() + 1 );
      values.reserve( parameters.size() + 1 );
      for( const auto& entry : parameters.m_entries ) {
         keywords.push_back( entry.m_keyword.c_str() );
         values.push_back( entry.m_value.c_str() );
      }
      keywords.push_back( nullptr );
      values.push_back( nullptr );
      // A dbname is always a literal database name, even if it looks like conninfo.
      return open_connection( keywords.data(), values.data(), 0 );
   }

   connection::connection( const private_key /*unused*/, const std::string& connection_info )
      : m_pgconn( PQconnectdb( connection_info.c_str() ), &PQfinish ),
        m_poll( internal::poll )
   {
      initialize();
   }

   connection::connection( const private_key /*unused*/, const connection_parameters& parameters )
      : m_pgconn( connect( parameters, &PQconnectdbParams ), &PQfinish ),
        m_poll( internal::poll )
   {
      initialize();
   }

   connection::connection( const private_key /*unused*/, std::unique_ptr< PGconn, decltype( &PQfinish ) > pgconn, const std::chrono::steady_clock::time_point created_at )
      : m_created_at( created_at ),
        m_pgconn( std::move( pgconn ) ),
        m_poll( internal::poll )
   {
      initialize();
   }

   void connection::initialize()
   {
      if( !is_open() ) {
         throw pq::connection_error( error_message() );
      }

      for( const auto* name : { "server_encoding", "client_encoding" } ) {
         const auto* value = PQparameterStatus( m_pgconn.get(), name );
         if( !value || std::string_view( value ) != "UTF8" ) {
            throw pq::connection_error( std::format( "taoPQ requires {} = UTF8 (reported: {})", name, value ? value : "unknown" ) );
         }
      }

      m_default_receiver = PQsetNoticeReceiver( m_pgconn.get(), nullptr, nullptr );
      if( PQsetnonblocking( m_pgconn.get(), 1 ) != 0 ) {
         throw pq::connection_error( error_message() );  // LCOV_EXCL_LINE
      }
   }

   void connection::validate_connection_info( const std::string_view connection_info )
   {
      if( connection_info.contains( '\0' ) ) {
         throw std::invalid_argument( "connection string contains a NUL character" );
      }
   }

   auto connection::create( const std::string& connection_info ) -> std::shared_ptr< connection >
   {
      validate_connection_info( connection_info );
      return std::make_shared< connection >( private_key(), connection_info );
   }

   auto connection::create( const connection_parameters& parameters ) -> std::shared_ptr< connection >
   {
      return std::make_shared< connection >( private_key(), parameters );
   }

   auto connection::create( const std::initializer_list< connection_parameters::entry > entries ) -> std::shared_ptr< connection >
   {
      return create( connection_parameters( entries ) );
   }

   auto connection::finish_connect( connection_attempt attempt, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
   {
      auto c = std::make_shared< connection >( private_key(), attempt.finish_native( deadline ), attempt.m_created_at );
      c->set_deadline( deadline );
      internal::check_connect_deadline( deadline );
      return c;
   }

   auto connection::create( const std::string& connection_info, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
   {
      internal::check_connect_deadline( deadline );
      return finish_connect( connect_start( connection_info ), deadline );
   }

   auto connection::create( const connection_parameters& parameters, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
   {
      internal::check_connect_deadline( deadline );
      return finish_connect( connect_start( parameters ), deadline );
   }

   auto connection::create( const std::initializer_list< connection_parameters::entry > entries, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
   {
      internal::check_connect_deadline( deadline );
      return finish_connect( connect_start( entries ), deadline );
   }

   auto connection::connect_start( const std::string& connection_info ) -> connection_attempt
   {
      validate_connection_info( connection_info );
      const auto start = std::chrono::steady_clock::now();
      return connection_attempt( PQconnectStart( connection_info.c_str() ), start );
   }

   auto connection::connect_start( const connection_parameters& parameters ) -> connection_attempt
   {
      const auto start = std::chrono::steady_clock::now();
      return connection_attempt( connect( parameters, &PQconnectStartParams ), start );
   }

   auto connection::connect_start( const std::initializer_list< connection_parameters::entry > entries ) -> connection_attempt
   {
      return connect_start( connection_parameters( entries ) );
   }

   auto connection::error_message() const -> const char*
   {
      return PQerrorMessage( m_pgconn.get() );
   }

   void connection::set_notification_handler( std::function< void( const notification& ) > handler )
   {
      if( !handler ) {
         reset_notification_handler();
         return;
      }
      m_notification_handler = std::make_shared< const global_handler >( std::move( handler ) );
   }

   auto connection::notification_handler_impl( const std::string_view channel ) const noexcept -> std::shared_ptr< const channel_handler >
   {
      const auto it = m_notification_handlers.find( channel );
      if( it != m_notification_handlers.end() ) {
         return it->second;
      }
      return {};
   }

   void connection::set_notification_handler_impl( const std::string_view channel, std::function< void( const char* payload ) > handler )
   {
      if( !handler ) {
         reset_notification_handler_impl( channel );
         return;
      }
      std::string key( channel );
      auto replacement = std::make_shared< const channel_handler >( std::move( handler ) );
      // Release the old callable only after the map update has completed.
      m_notification_handlers[ std::move( key ) ].swap( replacement );
   }

   void connection::reset_notification_handler_impl( const std::string_view channel ) noexcept
   {
      const auto it = m_notification_handlers.find( channel );
      if( it != m_notification_handlers.end() ) {
         static_cast< void >( m_notification_handlers.extract( it ) );
      }
   }

   void connection::set_error_verbosity( const pq::error_verbosity value )
   {
      switch( value ) {
         case pq::error_verbosity::terse:
         case pq::error_verbosity::default_verbosity:
         case pq::error_verbosity::verbose:
         case pq::error_verbosity::sqlstate:
            break;

         default:
            throw std::invalid_argument( "invalid error verbosity" );
      }
      if( m_pgconn ) {
         PQsetErrorVerbosity( m_pgconn.get(), static_cast< PGVerbosity >( value ) );
      }
      m_error_verbosity = value;
   }

   void connection::reset_error_verbosity() noexcept
   {
      if( m_pgconn ) {
         PQsetErrorVerbosity( m_pgconn.get(), PQERRORS_DEFAULT );
      }
      m_error_verbosity = pq::error_verbosity::default_verbosity;
   }

   void connection::set_error_context_visibility( const pq::error_context_visibility value )
   {
      switch( value ) {
         case pq::error_context_visibility::never:
         case pq::error_context_visibility::errors:
         case pq::error_context_visibility::always:
            break;

         default:
            throw std::invalid_argument( "invalid error context visibility" );
      }
      if( m_pgconn ) {
         PQsetErrorContextVisibility( m_pgconn.get(), static_cast< PGContextVisibility >( value ) );
      }
      m_error_context_visibility = value;
   }

   void connection::reset_error_context_visibility() noexcept
   {
      if( m_pgconn ) {
         PQsetErrorContextVisibility( m_pgconn.get(), PQSHOW_CONTEXT_ERRORS );
      }
      m_error_context_visibility = pq::error_context_visibility::errors;
   }

   auto connection::status() const noexcept -> connection_status
   {
      return static_cast< connection_status >( PQstatus( m_pgconn.get() ) );
   }

   auto connection::backend_pid() const noexcept -> int
   {
      return is_open() ? PQbackendPID( m_pgconn.get() ) : 0;
   }

   auto connection::server_version() const noexcept -> int
   {
      return is_open() ? PQserverVersion( m_pgconn.get() ) : 0;
   }

   auto connection::protocol_version() const noexcept -> int
   {
      return is_open() ? PQprotocolVersion( m_pgconn.get() ) : 0;
   }

   auto connection::ssl_in_use() const noexcept -> bool
   {
      return is_open() && PQsslInUse( m_pgconn.get() ) != 0;
   }

   auto connection::ssl_attribute_impl( const char* name ) const -> std::optional< std::string >
   {
      if( is_open() ) {
         if( const auto* value = PQsslAttribute( m_pgconn.get(), name ) ) {
            return value;
         }
      }
      return std::nullopt;
   }

   auto connection::ssl_attribute_names() const -> std::vector< std::string >
   {
      std::vector< std::string > names;
      if( is_open() ) {
         for( auto p = PQsslAttributeNames( m_pgconn.get() ); p && *p; ++p ) {
            names.emplace_back( *p );
         }
      }
      return names;
   }

   namespace
   {
      [[nodiscard]] auto connection_text( const connection& c, const auto get ) -> std::string
      {
         const auto* value = c.is_open() ? get( c.underlying_raw_ptr() ) : nullptr;
         return value ? value : "";
      }
   }  // namespace

   auto connection::database() const -> std::string
   {
      return connection_text( *this, PQdb );
   }

   auto connection::user() const -> std::string
   {
      return connection_text( *this, PQuser );
   }

   auto connection::host() const -> std::string
   {
      return connection_text( *this, PQhost );
   }

   auto connection::host_address() const -> std::string
   {
      return connection_text( *this, PQhostaddr );
   }

   auto connection::port() const -> std::string
   {
      return connection_text( *this, PQport );
   }

   auto connection::parameter_status_impl( const char* name ) const -> std::optional< std::string >
   {
      if( is_open() ) {
         if( const auto* value = PQparameterStatus( m_pgconn.get(), name ) ) {
            return value;
         }
      }
      return std::nullopt;
   }

   auto connection::transaction_status() const noexcept -> pq::transaction_status
   {
      return static_cast< pq::transaction_status >( PQtransactionStatus( m_pgconn.get() ) );
   }

   auto connection::pipeline_status() const noexcept -> pq::pipeline_status
   {
      return static_cast< pq::pipeline_status >( PQpipelineStatus( m_pgconn.get() ) );
   }

   void connection::enter_pipeline_mode()
   {
      enter_pipeline_mode_impl( false );
   }

   void connection::enter_pipeline_mode_impl( const bool managed )
   {
      check_not_dispatching();
      if( !is_open() ) {
         throw pq::connection_error( "cannot enter pipeline mode on a closed connection" );
      }
      if( m_pipeline || pipeline_status() != pq::pipeline_status::off ) {
         if( !managed && m_pipeline && !m_pipeline->managed ) {
            return;
         }
         throw std::logic_error( "pipeline mode already active" );
      }
      if( effective_transaction_status() == pq::transaction_status::active ) {
         throw pq::connection_error( "cannot enter pipeline mode with pending results" );
      }
      if( m_streaming_mode ) {
         throw std::logic_error( "cannot enter pipeline mode after a streamed query; execute a regular query first" );
      }
      const auto keep_alive = weak_from_this().lock();
      auto state = std::make_unique< pipeline_state >();
      state->managed = managed;
      const auto result = internal::connection_log( m_log ).call( &events::enter_pipeline_mode, *this, [ & ] {
         const auto entered = PQenterPipelineMode( m_pgconn.get() );
         if( entered != 0 ) {
            m_pipeline = std::move( state );
         }
         return entered;
      } );
      if( result == 0 ) {
         throw pq::connection_error( "unable to enter pipeline mode" );
      }
   }

   void connection::exit_pipeline_mode()
   {
      exit_pipeline_mode_impl( false );
   }

   void connection::exit_pipeline_mode_impl( const bool managed )
   {
      check_not_dispatching();
      if( !is_open() ) {
         throw pq::connection_error( "cannot exit pipeline mode on a closed connection" );
      }
      if( !m_pipeline && pipeline_status() == pq::pipeline_status::off && !managed ) {
         return;
      }
      if( !m_pipeline || m_pipeline->managed != managed ) {
         throw std::logic_error( "cannot exit pipeline mode owned by another caller" );
      }
      if( m_pipeline->needs_sync ) {
         throw pq::connection_error( "cannot exit pipeline mode before synchronization" );
      }
      if( !m_pipeline->groups.empty() ) {
         throw pq::connection_error( "cannot exit pipeline mode with pending results" );
      }
      const auto keep_alive = weak_from_this().lock();
      const auto result = internal::connection_log( m_log ).call( &events::exit_pipeline_mode, *this, [ & ] { return PQexitPipelineMode( m_pgconn.get() ); } );
      if( result == 0 ) {
         throw pq::connection_error( error_message() );
      }
      m_pipeline.reset();
   }

   void connection::check_pipeline() const
   {
      check_not_dispatching();
      if( !is_open() ) {
         throw pq::connection_error( "pipeline operation on a closed connection" );
      }
      if( !m_pipeline || pipeline_status() == pq::pipeline_status::off ) {
         throw std::logic_error( "operation requires pipeline mode" );
      }
   }

   void connection::send_flush_request()
   {
      check_pipeline();
      const auto keep_alive = shared_from_this();
      const auto owner = m_pipeline->managed ? m_current_transaction->shared_from_this() : nullptr;
      const auto result = internal::connection_log( m_log ).call( &events::send_flush_request, *this, [ this ] { return PQsendFlushRequest( m_pgconn.get() ); } );
      if( result == 0 ) {
         throw pq::connection_error( error_message() );
      }
   }

   void connection::pipeline_sync()
   {
      check_pipeline();
      const auto keep_alive = weak_from_this().lock();
      const auto owner = m_pipeline->managed ? m_current_transaction->shared_from_this() : nullptr;
      // Allocate before submission so a failed allocation leaves the group open for retry.
      m_pipeline->groups.push_back( m_pipeline->pending );
      const auto result = internal::connection_log( m_log ).call( &events::pipeline_sync, *this, [ this ] {
         if( !m_pgconn ) {
            throw pq::connection_error( "connection closed before pipeline sync" );
         }
         const auto sent = PQpipelineSync( m_pgconn.get() );
         if( sent != 0 ) {
            m_pipeline->pending = 0;
            m_pipeline->needs_sync = false;
         }
         return sent;
      } );
      if( result == 0 ) {
         // A failed flush can leave it unclear whether the Sync was queued.
         invalidate();
         throw pq::connection_error( "unable to sync pipeline" );
      }
   }

   auto connection::is_busy() const -> bool
   {
      check_not_dispatching();
      const auto keep_alive = weak_from_this().lock();
      return is_busy_impl();
   }

   auto connection::is_busy_impl() const -> bool
   {
      const auto result = internal::connection_log( m_log ).call( &events::is_busy, *this, [ this ] {
         return receive( [ this ] { return PQisBusy( m_pgconn.get() ); } );
      } );
      return result != 0;
   }

   auto connection::flush() -> bool
   {
      check_not_dispatching();
      const auto keep_alive = weak_from_this().lock();
      return flush_impl();
   }

   auto connection::flush_impl( const PGresult* pending ) -> bool
   {
      if( !m_pgconn ) {
         throw_connection_error( "PQflush()", pending );
      }
      const auto result = internal::connection_log( m_log ).call( &events::flush, *this, [ & ] {
         if( !m_pgconn ) {
            throw_connection_error( "PQflush()", pending );
         }
         return PQflush( m_pgconn.get() );
      } );
      switch( result ) {
         case 0:
            return false;

         case 1:
            return true;

         default:
            throw_connection_error( "PQflush()", pending );
      }
   }

   void connection::consume_input()
   {
      check_not_dispatching();
      const auto keep_alive = weak_from_this().lock();
      consume_input_impl();
   }

   void connection::consume_input_impl( const PGresult* pending )
   {
      if( !m_pgconn ) {
         throw_connection_error( "PQconsumeInput()", pending );
      }
      try {
         const auto result = internal::connection_log( m_log ).call( &events::consume_input, *this, [ this, pending ] {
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

   auto connection::direct() -> std::shared_ptr< pq::transaction >
   {
      check_not_dispatching();
      return std::make_shared< internal::autocommit_transaction >( shared_from_this() );
   }

   auto connection::transaction() -> std::shared_ptr< pq::transaction >
   {
      return transaction( isolation_level::default_isolation_level );
   }

   auto connection::transaction( const access_mode am, const isolation_level il ) -> std::shared_ptr< pq::transaction >
   {
      return transaction( il, am );
   }

   auto connection::transaction( const isolation_level il, const access_mode am ) -> std::shared_ptr< pq::transaction >
   {
      check_not_dispatching();
      std::string statement;
      auto tr = std::make_shared< internal::top_level_transaction >( shared_from_this(), il, am, statement );
      tr->execute_control( statement.c_str(), operation_deadline(), pq::transaction_status::in_transaction );
      return tr;
   }

   auto connection::transaction_start() -> transaction_attempt
   {
      return transaction_start( isolation_level::default_isolation_level );
   }

   auto connection::transaction_start( const access_mode am, const isolation_level il ) -> transaction_attempt
   {
      return transaction_start( il, am );
   }

   auto connection::transaction_start( const isolation_level il, const access_mode am ) -> transaction_attempt
   {
      check_not_dispatching();
      const auto c = shared_from_this();
      const internal::nonblocking_guard cleanup( c );
      std::string statement;
      const auto tr = std::make_shared< internal::top_level_transaction >( c, il, am, statement );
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
      if( deadline && std::chrono::steady_clock::now() >= *deadline ) {
         if( replay ) {
            std::throw_with_nested( timeout_reached( "deadline expired before transaction retry" ) );
         }
         throw timeout_reached( "transaction deadline expired" );
      }
   }

   auto connection::cleanup_attempt( const std::shared_ptr< pq::transaction >& tr ) -> bool
   {
      if( !tr->connection() ) {
         // Only the helper can finish the transaction. A typed rejection from
         // COMMIT has already ended it, even if response cleanup failed.
         return true;
      }
      tr->m_managed = false;
      if( !is_open() ) {
         return false;
      }
      if( m_current_transaction != tr.get() || pipeline_status() != pq::pipeline_status::off || is_idle() ) {
         // An escaped child or manual transaction control prevents safe rollback.
         invalidate();
         return false;
      }
      // An exception from another connection must not replay a healthy transaction.
      const bool failed = transaction_status() == pq::transaction_status::error && tr.use_count() == 1;
      tr->rollback();
      return failed;
   }

   auto connection::pipeline() -> std::shared_ptr< pq::pipeline >
   {
      return direct()->pipeline();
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
         throw pq::connection_error( "cannot manage prepared statements with pending results" );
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
         throw pq::connection_error( error_message() );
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

   void connection::listen_impl( const std::string_view channel )
   {
      connection::execute( std::format( "LISTEN {}", connection::escape_identifier( channel ).get() ) );
   }

   void connection::unlisten_impl( const std::string_view channel )
   {
      connection::execute( std::format( "UNLISTEN {}", connection::escape_identifier( channel ).get() ) );
   }

   void connection::notify_impl( const std::string_view channel, const std::string_view payload )
   {
      connection::execute( "SELECT pg_catalog.pg_notify( $1, $2 )", channel, payload );
   }

   void connection::check_not_dispatching() const
   {
      if( m_operation_active ) {
         throw std::logic_error( "connection operation in progress" );
      }
      if( m_dispatching ) {
         throw std::logic_error( "connection operation during callback" );
      }
   }

   void connection::dispatch_notifications( const notification_delivery mode )
   {
      const internal::recursion_guard guard( m_dispatching, "recursive notification delivery" );
      if( mode == notification_delivery::read_input ) {
         consume_input_impl();
      }

      // Automatic delivery must not interrupt a pending database response.
      const auto invoke = [ this, mode ]( const auto& handler, const auto& argument ) {
         try {
            handler( argument );
         }
         catch( ... ) {
            if( mode != notification_delivery::automatic ) {
               throw;
            }
            if( !m_notification_exception ) {
               m_notification_exception = std::current_exception();
            }
         }
      };
      // Releasing an active transaction, pipeline or COPY object can close the connection.
      while( m_pgconn ) {
         auto pgnotify = receive( [ this ] {
            return std::unique_ptr< PGnotify, decltype( &PQfreemem ) >( PQnotifies( m_pgconn.get() ), &PQfreemem );
         } );
         if( !pgnotify ) {
            return;
         }
         const notification notify( pgnotify.release() );
         // Select both handlers before any callback can change the registrations.
         const auto global = notification_handler();
         const auto channel = notification_handler( notify.channel() );
         internal::connection_log( m_log ).invoke( &events::notification, *this, notify );
         if( m_pgconn && global ) {
            invoke( *global, notify );
         }
         if( m_pgconn && channel ) {
            invoke( *channel, notify.payload() );
         }
      }
      throw pq::connection_error( "connection closed during notification delivery" );
   }

   void connection::handle_notifications()
   {
      check_not_dispatching();
      shared_from_this()->dispatch_notifications( notification_delivery::buffered );
   }

   void connection::get_notifications()
   {
      check_not_dispatching();
      shared_from_this()->dispatch_notifications( notification_delivery::read_input );
   }

   auto connection::socket() const -> int
   {
      const auto fd = PQsocket( m_pgconn.get() );
      if( fd < 0 ) {
         throw pq::error( "PQsocket(): unable to retrieve file descriptor" );  // LCOV_EXCL_LINE
      }
      return fd;
   }

   auto connection::password_impl( const char* passwd, const char* user, const char* algorithm ) -> std::string
   {
      const std::unique_ptr< char, decltype( &PQfreemem ) > buffer( PQencryptPasswordConn( m_pgconn.get(), passwd, user, algorithm ), &PQfreemem );
      if( !buffer ) {
         throw pq::error( error_message() );
      }
      return buffer.get();
   }

}  // namespace tao::pq
