// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CONNECTION_HPP
#define TAO_PQ_CONNECTION_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <initializer_list>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/access_mode.hpp>
#include <tao/pq/cancel_handle.hpp>
#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/connection_parameters.hpp>
#include <tao/pq/connection_status.hpp>
#include <tao/pq/error_context_visibility.hpp>
#include <tao/pq/error_verbosity.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/channel_name.hpp>
#include <tao/pq/internal/identifier.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/internal/query_state.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/isolation_level.hpp>
#include <tao/pq/log.hpp>
#include <tao/pq/notice.hpp>
#include <tao/pq/notification.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/pipeline_status.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/prepared.hpp>
#include <tao/pq/prepared_attempt.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/query_stream.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/result_status.hpp>
#include <tao/pq/statement_type.hpp>
#include <tao/pq/text_type.hpp>
#include <tao/pq/transaction.hpp>
#include <tao/pq/transaction_retry_options.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   class connection_pool;
   class pipeline;
   class table_reader;
   class table_writer;

   namespace internal
   {
      class copy_operation;
      class exclusive_operation;

      template< typename G >
      class log_dispatch;

   }  // namespace internal

   class connection final
      : public std::enable_shared_from_this< connection >
   {
   private:
      friend class connection_attempt;
      friend class connection_pool;
      friend class deallocate_attempt;
      friend class describe_attempt;
      friend class large_object;
      friend class pipeline;
      friend class prepare_attempt;
      friend class query_attempt;
      friend class table_reader;
      friend class table_writer;
      friend class transaction;
      friend class internal::query_state;

      friend class internal::copy_operation;
      friend class internal::exclusive_operation;
      friend class internal::prepared_operation;
      friend class internal::transaction_operation;
      friend class internal::callback_guard;
      friend class internal::nonblocking_guard;

      template< typename G >
      friend class internal::log_dispatch;

      using notice_callback = std::function< void( const pq::notice& ) >;
      using global_handler = std::function< void( const notification& ) >;
      using channel_handler = std::function< void( const char* ) >;

      const std::chrono::steady_clock::time_point m_created_at = std::chrono::steady_clock::now();
      std::unique_ptr< PGconn, decltype( &PQfinish ) > m_pgconn;
      pq::error_verbosity m_error_verbosity = pq::error_verbosity::default_verbosity;
      pq::error_context_visibility m_error_context_visibility = pq::error_context_visibility::errors;
      // The current transaction, pipeline or COPY guard owns the connection.
      // Children keep their previous owner alive until they restore it.
      internal::query_state* m_current_query = nullptr;
      std::uint64_t m_savepoint_id = 0;
      // libpq can retain a non-pipelined query's result mode until the next regular send.
      bool m_streaming_mode = false;

      class pipeline_state final
      {
         const bool m_managed;
         // Even after a flush returns every command result, the group still needs a Sync.
         bool m_needs_sync = false;
         std::size_t m_pending = 0;          // Unread commands in the open group.
         std::list< std::size_t > m_groups;  // Unread commands before each queued Sync.

      public:
         enum class next_result
         {
            none,
            command,
            sync_boundary
         };

         explicit pipeline_state( const bool managed )
            : m_managed( managed )
         {}

         [[nodiscard]] auto managed() const noexcept -> bool
         {
            return m_managed;
         }

         [[nodiscard]] auto needs_sync() const noexcept -> bool
         {
            return m_needs_sync;
         }

         [[nodiscard]] auto has_sync() const noexcept -> bool
         {
            return !m_groups.empty();
         }

         [[nodiscard]] auto next() const noexcept -> next_result;
         void command_sent() noexcept;
         void command_completed() noexcept;
         void prepare_sync();
         void sync_sent() noexcept;
         void sync_consumed() noexcept;
      };

      std::unique_ptr< pipeline_state > m_pipeline;
      mutable bool m_dispatching = false;
      bool m_polling = false;
      bool m_nonblocking_read = false;
      bool m_nonblocking_cleanup = false;
      // One nonblocking query, transaction, prepared statement or COPY operation
      // can reserve the protocol across calls, even while libpq reports idle.
      enum class exclusive_operation_kind : unsigned char
      {
         none,
         transaction,
         prepared_statement,
         query,
         copy
      };
      exclusive_operation_kind m_exclusive_operation = exclusive_operation_kind::none;
      // The command result can precede a late error and the response separator.
      internal::native_result m_partial_result;
      PQnoticeReceiver m_default_receiver = nullptr;
      std::shared_ptr< const notice_callback > m_notice_handler;
      mutable std::exception_ptr m_notice_exception;
      bool m_discard_on_return = false;
      std::optional< std::chrono::milliseconds > m_timeout;
      std::optional< std::chrono::steady_clock::time_point > m_deadline;
      // Initialization and retry callbacks may shorten the active deadline but cannot extend it.
      std::optional< std::chrono::steady_clock::time_point > m_deadline_limit;
      std::function< poll::callback > m_poll;
      std::shared_ptr< const global_handler > m_notification_handler;
      std::exception_ptr m_notification_exception;
      std::map< std::string, std::shared_ptr< const channel_handler >, std::less<> > m_notification_handlers;
      std::shared_ptr< const log > m_log;

      [[nodiscard]] static auto connect( const connection_parameters& parameters, decltype( &PQconnectdbParams ) open_connection ) -> PGconn*;
      void initialize();

      [[nodiscard]] static auto connect_start_impl( const char* connection_info ) -> connection_attempt;

      [[nodiscard]] auto escape_identifier( const std::string_view identifier ) const -> std::unique_ptr< char, decltype( &PQfreemem ) >;
      [[nodiscard]] auto quote_identifier_impl( std::span< const std::string_view > identifiers ) const -> std::string;

      [[nodiscard]] auto attempt_rollback() const noexcept -> bool;

      [[nodiscard]] auto cleanup_attempt( const std::shared_ptr< pq::transaction >& tr ) -> bool;

      class retry_deadline_guard
      {
         connection& m_connection;
         const std::optional< std::chrono::steady_clock::time_point > m_previous;
         const std::optional< std::chrono::steady_clock::time_point > m_previous_limit;

      public:
         retry_deadline_guard( connection& c, std::chrono::steady_clock::time_point deadline ) noexcept;
         ~retry_deadline_guard();

         retry_deadline_guard( const retry_deadline_guard& ) = delete;
         retry_deadline_guard( retry_deadline_guard&& ) = delete;
         void operator=( const retry_deadline_guard& ) = delete;
         void operator=( retry_deadline_guard&& ) = delete;
      };

      static void check_retry_deadline( const std::optional< std::chrono::steady_clock::time_point >& deadline, bool replay = false );

      template< typename Source, typename F >
#if defined( __clang__ ) && defined( _MSC_VER )
      // When inlined, clang-cl can restore stale caller locals after a rethrow.
      // https://github.com/llvm/llvm-project/issues/256723
      // Remove once supported versions preserve callback writes during unwinding.
      [[clang::noinline]]
#endif
      static auto retry_transaction_impl( const std::shared_ptr< Source >& source, F& f, transaction_retry_options&& options )
      {
         const auto [ max_attempts, isolation, access, on_retry, deadline ] = std::move( options );
         if( max_attempts == 0 ) {
            throw std::invalid_argument( "max_attempts must be positive" );
         }
         constexpr bool pooled = std::is_same_v< Source, connection_pool >;
         auto limit = deadline;
         if constexpr( !pooled ) {
            if( limit && source->m_deadline && ( *source->m_deadline < *limit ) ) {
               limit = source->m_deadline;
            }
         }
         check_retry_deadline( limit );
         for( std::size_t attempt = 1;; ++attempt ) {
            // Acquisition and START failures are outside the replay boundary.
            std::shared_ptr< connection > c;
            if constexpr( pooled ) {
               c = limit ? source->connection( *limit ) : source->connection();
            }
            else {
               c = source;
            }
            std::optional< retry_deadline_guard > guard;
            if( limit ) {
               guard.emplace( *c, *limit );
            }
            const auto tr = c->transaction( isolation, access );
            tr->m_managed = true;
            const auto commit = [ & ] {
               if( tr.use_count() != 1 ) {
                  throw std::logic_error( "transaction retained beyond retry callback" );
               }
               check_retry_deadline( limit );
               tr->m_managed = false;
               tr->commit();
            };
            const auto retry = [ & ]( const sql_error& e ) {
               if( !c->cleanup_attempt( tr ) || ( attempt == max_attempts ) || ( !pooled && !c->is_open() ) ) {
                  throw;
               }
               if constexpr( pooled ) {
                  guard.reset();
                  c.reset();  // Return the checkout before the application waits or logs.
               }
               // Check inside the SQL exception handler so expiry retains its diagnostics.
               check_retry_deadline( limit, true );
               if( on_retry ) {
                  on_retry( attempt, e );
                  check_retry_deadline( limit, true );
               }
            };
            try {
               check_retry_deadline( limit );
               if constexpr( std::is_void_v< internal::retry_result< F > > ) {
                  std::invoke( f, tr );
                  commit();
                  return;
               }
               else {
                  using value_type = std::remove_cv_t< internal::retry_result< F > >;
                  // Preserve cv-qualifiers so construction after COMMIT matches the noexcept check in retry_value.
                  auto&& value = std::invoke( f, tr );
                  commit();
                  return value_type( std::move( value ) );
               }
            }
            catch( const serialization_failure& e ) {
               retry( e );
            }
            catch( const deadlock_detected& e ) {
               retry( e );
            }
            catch( ... ) {
               (void)c->cleanup_attempt( tr );
               throw;
            }
         }
      }

      // PQisBusy or PQnotifies can parse ReadyForQuery while taoPQ still
      // owes the caller a result. Public status queries report libpq's state.
      [[nodiscard]] auto effective_transaction_status() const noexcept -> pq::transaction_status
      {
         return m_partial_result ? pq::transaction_status::active : transaction_status();
      }

      [[nodiscard]] auto current_owner_description() const noexcept -> std::string_view;

      // Use a snapshot for one eligibility check. Callbacks and protocol I/O
      // can change the state before the next operation.
      struct command_state
      {
         pq::transaction_status transaction;
         bool pipelined;

         [[nodiscard]] auto pending() const noexcept -> bool
         {
            return transaction == pq::transaction_status::active;
         }

         [[nodiscard]] auto allows( const pq::transaction_status expected ) const noexcept -> bool
         {
            return !pipelined && ( transaction == expected );
         }

         [[nodiscard]] auto description() const noexcept -> std::string_view;
      };

      [[nodiscard]] auto current_command_state() const noexcept -> command_state
      {
         return { effective_transaction_status(), pipeline_status() != pq::pipeline_status::off };
      }

      [[nodiscard]] auto protocol_rejection_reason( const bool needs_reset ) const noexcept -> std::string_view
      {
         // Sending DISCARD ALL clears libpq's retained streaming mode before pipeline entry.
         if( m_streaming_mode && !needs_reset ) {
            return "streaming mode requires a regular query before reuse";
         }
         if( m_pipeline ) {
            return "pipeline mode is active";
         }
         const auto state = current_command_state();
         if( !state.allows( pq::transaction_status::idle ) ) {
            return state.description();
         }
         return {};
      }

      void enter_pipeline_mode_impl( bool managed );
      void exit_pipeline_mode_impl( bool managed );
      void check_pipeline() const;

      void send_params( const internal::statement statement,
                        const int n_params,
                        const Oid types[],
                        const char* const values[],
                        const int lengths[],
                        const int formats[] );

      [[nodiscard]] auto operation_deadline() const noexcept -> internal::deadline
      {
         if( m_timeout ) {
            const auto relative = internal::timeout_deadline( std::chrono::steady_clock::now(), *m_timeout );
            if( !m_deadline || ( relative < *m_deadline ) ) {
               return { relative, true, m_deadline };
            }
         }
         if( m_deadline ) {
            return { *m_deadline, true, m_deadline };
         }
         // Only these callbacks observe the start time of an unlimited operation.
         if( m_log && ( m_log->connection.get_result.before || m_log->connection.wait ) ) {
            return { std::chrono::steady_clock::now(), false, std::nullopt };
         }
         return {};
      }

      [[noreturn]] void throw_timeout( const char* message );
      void check_deadline( internal::deadline end );
      void wait( const bool wait_for_write, const internal::deadline end );
      void invalidate() noexcept;
      [[nodiscard]] auto error_message_raw() const noexcept -> const char*;
      [[noreturn]] void throw_connection_error( std::string_view operation, const PGresult* result );
      void cancel();

      enum class notification_delivery
      {
         automatic,
         buffered,
         read_input
      };

      [[nodiscard]] auto notification_handler_impl( std::string_view channel ) const noexcept -> std::shared_ptr< const channel_handler >;
      void set_notification_handler_impl( std::string_view channel, channel_handler handler );
      void reset_notification_handler_impl( std::string_view channel ) noexcept;

      void listen_impl( std::string_view channel );
      void unlisten_impl( std::string_view channel );
      void notify_impl( std::string_view channel, std::string_view payload );

      template< typename F >
      auto receive( F read ) const;
      void dispatch_notices( std::span< const pq::notice > notices ) const noexcept;
      void check_protocol_access() const;
      void begin_exclusive_operation( exclusive_operation_kind kind ) noexcept;
      void end_exclusive_operation() noexcept;
      [[nodiscard]] auto make_cancel_handle_impl() -> cancel_handle;
      [[nodiscard]] auto is_busy_impl() const -> bool;
      [[nodiscard]] auto try_flush_impl( const PGresult* pending = nullptr ) -> bool;
      void consume_input_impl( const PGresult* pending = nullptr );
      void dispatch_notifications_impl( notification_delivery mode );

      // With no deadline pointer, return false without changing result if input is needed.
      // On success, result owns one PGresult or is empty for a response separator.
      [[nodiscard]] auto read_native_result( internal::native_result& result, const internal::deadline* end ) -> bool;
      [[nodiscard]] auto read_native_result( internal::deadline end ) -> internal::native_result;
      [[nodiscard]] auto require_first_result( internal::deadline end, const char* missing ) -> internal::native_result;

      // A late error can replace the provisional result. On false, retain it and resume later.
      [[nodiscard]] auto complete_response( internal::native_result& result, const internal::deadline* end ) -> bool;
      [[nodiscard]] auto complete_response( internal::native_result result, internal::deadline end ) -> internal::native_result;
      void expect_response_end( internal::deadline end );

      enum class prepared_command
      {
         prepare,
         describe,
         deallocate
      };

      void check_prepared_command( const char* name ) const;
      void send_prepared_command( prepared_command command, const char* name, const char* statement, const internal::deadline* end = nullptr );
      [[nodiscard]] auto start_prepared_command( prepared_command command, const char* name, const char* statement = nullptr ) -> std::unique_ptr< internal::prepared_operation >;
      auto execute_prepared_command( prepared_command command, const char* name, const char* statement = nullptr ) -> internal::native_result;

      [[nodiscard]] auto ssl_attribute_impl( const char* name ) const -> std::optional< std::string >;
      [[nodiscard]] auto parameter_status_impl( const char* name ) const -> std::optional< std::string >;
      [[nodiscard]] auto password_impl( const char* passwd, const char* user, const char* algorithm ) -> std::string;

      [[nodiscard]] auto start_copy( result_status expected, internal::deadline end ) -> internal::native_result;

      enum class copy_end
      {
         read,
         drain,
         cancel,
         commit,
         abort
      };

      [[nodiscard]] auto finish_copy( copy_end action, const internal::deadline end ) -> internal::native_result;

      using copy_buffer = std::unique_ptr< char, decltype( &PQfreemem ) >;

      static constexpr std::size_t copy_chunk_size = 1024 * 1024;

      [[nodiscard]] auto try_get_copy_data( copy_buffer& buffer, const internal::deadline* end = nullptr ) -> std::optional< std::size_t >;
      [[nodiscard]] auto try_put_copy_data( std::string_view data, const internal::deadline* end = nullptr ) -> bool;
      [[nodiscard]] auto try_put_copy_end( const char* error_message, const internal::deadline* end = nullptr ) -> bool;

      [[nodiscard]] auto get_copy_data( copy_buffer& buffer, const internal::deadline end ) -> std::size_t;

      void put_copy_data( std::string_view data, std::size_t& queued, internal::deadline end );
      void put_copy_end( internal::deadline end, const char* error_message = nullptr );

      void clear_copy_data( const internal::deadline end );

      [[nodiscard]] static auto finish_connect( connection_attempt attempt, std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >;

      // pass-key idiom
      class private_key final
      {
         private_key() = default;
         friend class connection;
         friend class connection_attempt;
         friend class connection_pool;
      };

   public:
      connection( const private_key /*unused*/, const char* connection_info );
      connection( const private_key key, const std::string& connection_info )
         : connection( key, connection_info.c_str() )
      {}
      connection( const private_key /*unused*/, const connection_parameters& parameters );
      connection( const private_key /*unused*/, std::unique_ptr< PGconn, decltype( &PQfinish ) > pgconn, std::chrono::steady_clock::time_point created_at );
      ~connection() = default;

      connection( const connection& ) = delete;
      connection( connection&& ) = delete;
      void operator=( const connection& ) = delete;
      void operator=( connection&& ) = delete;

      template< text_type T >
      [[nodiscard]] static auto create( T&& connection_info ) -> std::shared_ptr< connection >
      {
         return std::make_shared< connection >( private_key(), internal::checked_text( connection_info ).c_str() );
      }

      [[nodiscard]] static auto create( const connection_parameters& parameters ) -> std::shared_ptr< connection >;
      [[nodiscard]] static auto create( std::initializer_list< connection_parameters::entry > entries ) -> std::shared_ptr< connection >;

      template< text_type T >
      [[nodiscard]] static auto create( T&& connection_info, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
      {
         internal::check_connect_deadline( deadline );
         return finish_connect( connect_start( connection_info ), deadline );
      }

      [[nodiscard]] static auto create( const connection_parameters& parameters, std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >;
      [[nodiscard]] static auto create( std::initializer_list< connection_parameters::entry > entries, std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >;

      template< text_type T >
      [[nodiscard]] static auto connect_start( T&& connection_info ) -> connection_attempt
      {
         return connect_start_impl( internal::checked_text( connection_info ).c_str() );
      }

      [[nodiscard]] static auto connect_start( const connection_parameters& parameters ) -> connection_attempt;
      [[nodiscard]] static auto connect_start( std::initializer_list< connection_parameters::entry > entries ) -> connection_attempt;

      [[nodiscard]] auto created_at() const noexcept -> std::chrono::steady_clock::time_point
      {
         return m_created_at;
      }

      void close();

      void discard_on_return() noexcept
      {
         m_discard_on_return = true;
      }

      [[nodiscard]] auto error_message() const -> std::string;

      [[nodiscard]] auto error_verbosity() const noexcept -> pq::error_verbosity
      {
         return m_error_verbosity;
      }

      void set_error_verbosity( pq::error_verbosity value );
      void reset_error_verbosity() noexcept;

      [[nodiscard]] auto error_context_visibility() const noexcept -> pq::error_context_visibility
      {
         return m_error_context_visibility;
      }

      void set_error_context_visibility( pq::error_context_visibility value );
      void reset_error_context_visibility() noexcept;

      [[nodiscard]] auto poll_callback() const noexcept -> const std::function< poll::callback >&
      {
         return m_poll;
      }

      void set_poll_callback( std::function< poll::callback > poll_cb )
      {
         if( m_polling ) {
            throw std::logic_error( "cannot replace an executing polling callback" );
         }
         if( !poll_cb ) {
            poll_cb = internal::poll;
         }
         m_poll.swap( poll_cb );
      }

      void reset_poll_callback()
      {
         set_poll_callback( {} );
      }

      [[nodiscard]] auto notice_handler() const noexcept -> std::shared_ptr< const std::function< void( const pq::notice& ) > >
      {
         return m_notice_handler;
      }

      void set_notice_handler( std::function< void( const pq::notice& ) > handler );

      void reset_notice_handler() noexcept
      {
         m_notice_handler.reset();
      }

      [[nodiscard]] auto take_notice_exception() noexcept -> std::exception_ptr
      {
         return std::exchange( m_notice_exception, nullptr );
      }

      [[nodiscard]] auto notification_handler() const noexcept -> std::shared_ptr< const std::function< void( const notification& ) > >
      {
         return m_notification_handler;
      }

      void set_notification_handler( std::function< void( const notification& ) > handler );

      void reset_notification_handler() noexcept
      {
         m_notification_handler.reset();
      }

      template< text_type C >
      [[nodiscard]] auto notification_handler( C&& channel ) const noexcept -> std::shared_ptr< const std::function< void( const char* payload ) > >
      {
         if( internal::text_error( channel ) ) {
            return {};
         }
         return notification_handler_impl( channel );
      }

      template< text_type C >
      void set_notification_handler( C&& channel, std::function< void( const char* payload ) > handler )
      {
         set_notification_handler_impl( internal::checked_channel_name( channel ), std::move( handler ) );
      }

      template< text_type C >
      void reset_notification_handler( C&& channel ) noexcept
      {
         if( !internal::text_error( channel ) ) {
            reset_notification_handler_impl( channel );
         }
      }

      [[nodiscard]] auto log_handler() const noexcept -> std::shared_ptr< const pq::log >
      {
         return m_log;
      }

      void set_log_handler( std::shared_ptr< const pq::log > log ) noexcept
      {
         m_log.swap( log );
      }

      void reset_log_handler() noexcept
      {
         set_log_handler( nullptr );
      }

      [[nodiscard]] auto status() const noexcept -> connection_status;
      [[nodiscard]] auto backend_pid() const noexcept -> int;
      [[nodiscard]] auto server_version() const noexcept -> int;
      [[nodiscard]] auto protocol_version() const noexcept -> int;
      [[nodiscard]] auto ssl_in_use() const noexcept -> bool;

      template< text_type T >
      [[nodiscard]] auto ssl_attribute( T&& name ) const -> std::optional< std::string >
      {
         return ssl_attribute_impl( internal::checked_text( name ).c_str() );
      }

      [[nodiscard]] auto ssl_attribute_names() const -> std::vector< std::string >;

      [[nodiscard]] auto database() const -> std::string;
      [[nodiscard]] auto user() const -> std::string;
      [[nodiscard]] auto host() const -> std::string;
      [[nodiscard]] auto host_address() const -> std::string;
      [[nodiscard]] auto port() const -> std::string;

      template< text_type T >
      [[nodiscard]] auto parameter_status( T&& name ) const -> std::optional< std::string >
      {
         return parameter_status_impl( internal::checked_text( name ).c_str() );
      }

      [[nodiscard]] auto transaction_status() const noexcept -> pq::transaction_status;

      [[nodiscard]] auto pipeline_status() const noexcept -> pq::pipeline_status;
      void enter_pipeline_mode();
      void exit_pipeline_mode();

      void send_flush_request();
      void pipeline_sync();

      [[nodiscard]] auto is_open() const noexcept -> bool
      {
         return status() == connection_status::ok;
      }

      [[nodiscard]] auto is_idle() const noexcept -> bool
      {
         return transaction_status() == transaction_status::idle;
      }

      [[nodiscard]] auto is_busy() const -> bool;

      [[nodiscard]] auto try_flush() -> bool;

      void consume_input();

      [[nodiscard]] auto make_cancel_handle() -> cancel_handle;

      [[nodiscard]] auto direct() -> std::shared_ptr< pq::transaction >;

      [[nodiscard]] auto transaction() -> std::shared_ptr< pq::transaction >;
      [[nodiscard]] auto transaction( const access_mode am, const isolation_level il = isolation_level::default_isolation_level ) -> std::shared_ptr< pq::transaction >;
      [[nodiscard]] auto transaction( const isolation_level il, const access_mode am = access_mode::default_access_mode ) -> std::shared_ptr< pq::transaction >;

      [[nodiscard]] auto transaction_start() -> transaction_attempt;
      [[nodiscard]] auto transaction_start( const access_mode am, const isolation_level il = isolation_level::default_isolation_level ) -> transaction_attempt;
      [[nodiscard]] auto transaction_start( const isolation_level il, const access_mode am = access_mode::default_access_mode ) -> transaction_attempt;

      template< internal::retry_callable F >
      auto retry_transaction( F&& f, transaction_retry_options options = {} )
      {
         return pq::connection::retry_transaction_impl( shared_from_this(), f, std::move( options ) );
      }

      [[nodiscard]] auto pipeline() -> std::shared_ptr< pq::pipeline >;

      template< text_type T, text_type... Ts >
      [[nodiscard]] auto quote_identifier( T&& first, Ts&&... rest ) const -> std::string
      {
         const std::string_view identifiers[] = { internal::checked_identifier( first ), internal::checked_identifier( rest )... };
         return quote_identifier_impl( identifiers );
      }

      template< text_type N, text_type T >
      auto prepare( N&& name, T&& statement ) -> prepared
      {
         const auto sql = internal::checked_text( statement );
         // Moving from the name could invalidate SQL borrowed from the same string.
         prepared id( name );
         execute_prepared_command( prepared_command::prepare, id.name().c_str(), sql.c_str() );
         return id;
      }

      template< text_type T >
      [[nodiscard]] auto describe( T&& name ) -> result
      {
         return describe( prepared( name ) );
      }

      [[nodiscard]] auto describe( const prepared& id ) -> result
      {
         return pq::result( execute_prepared_command( prepared_command::describe, id.name().c_str() ) );
      }

      [[nodiscard]] auto describe( const prepared_literal id ) -> result
      {
         return pq::result( execute_prepared_command( prepared_command::describe, internal::literal_name( id ) ) );
      }

      template< text_type T >
      void deallocate( T&& name )
      {
         deallocate( prepared( name ) );
      }

      void deallocate( const prepared& id )
      {
         execute_prepared_command( prepared_command::deallocate, id.name().c_str() );
      }

      void deallocate( const prepared_literal id )
      {
         execute_prepared_command( prepared_command::deallocate, internal::literal_name( id ) );
      }

      template< text_type N, text_type T >
      [[nodiscard]] auto prepare_start( N&& name, T&& statement ) -> prepare_attempt
      {
         const auto sql = internal::checked_text( statement );
         // As in prepare(), copy the name before submission without moving from aliased SQL.
         return prepare_attempt( *this, prepared( name ), sql.c_str() );
      }

      template< text_type T >
      [[nodiscard]] auto describe_start( T&& name ) -> describe_attempt
      {
         const prepared id( name );
         return describe_attempt( *this, id.name().c_str() );
      }

      [[nodiscard]] auto describe_start( const prepared& id ) -> describe_attempt
      {
         // A send callback may replace the caller's identifier during submission.
         return describe_attempt( *this, std::string( id.name() ).c_str() );
      }

      [[nodiscard]] auto describe_start( const prepared_literal id ) -> describe_attempt
      {
         return describe_attempt( *this, internal::literal_name( id ) );
      }

      template< text_type T >
      [[nodiscard]] auto deallocate_start( T&& name ) -> deallocate_attempt
      {
         const prepared id( name );
         return deallocate_attempt( *this, id.name().c_str() );
      }

      [[nodiscard]] auto deallocate_start( const prepared& id ) -> deallocate_attempt
      {
         // A send callback may replace the caller's identifier during submission.
         return deallocate_attempt( *this, std::string( id.name() ).c_str() );
      }

      [[nodiscard]] auto deallocate_start( const prepared_literal id ) -> deallocate_attempt
      {
         return deallocate_attempt( *this, internal::literal_name( id ) );
      }

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      auto execute( S&& statement, As&&... as ) -> result
      {
         const internal::checked_statement checked( statement );
         return pq::transaction::make_local_direct( *this ).execute_impl( checked.get(), std::forward< As >( as )... );
      }

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      [[nodiscard]] auto execute_start( S&& statement, As&&... as ) -> query_attempt
      {
         return direct()->execute_start( std::forward< S >( statement ), std::forward< As >( as )... );
      }

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      [[nodiscard]] auto stream_start( const stream_options options, S&& statement, As&&... as ) -> query_stream
      {
         return direct()->stream_start( options, std::forward< S >( statement ), std::forward< As >( as )... );
      }

      template< text_type C >
      void listen( C&& channel )
      {
         listen_impl( internal::checked_channel_name( channel ) );
      }

      template< text_type C >
      void unlisten( C&& channel )
      {
         unlisten_impl( internal::checked_channel_name( channel ) );
      }

      template< text_type C >
      void notify( C&& channel )
      {
         notify_impl( internal::checked_channel_name( channel ), {} );
      }

      template< text_type C, text_type P >
      void notify( C&& channel, P&& payload )
      {
         notify_impl( internal::checked_channel_name( channel ), internal::checked_text_view( payload ) );
      }

      [[nodiscard]] auto take_notification_exception() noexcept -> std::exception_ptr
      {
         return std::exchange( m_notification_exception, nullptr );
      }

      void dispatch_notifications();
      void read_and_dispatch_notifications();

      [[nodiscard]] auto socket() const -> int;

      [[nodiscard]] auto deadline() const noexcept -> std::optional< std::chrono::steady_clock::time_point >
      {
         return m_deadline;
      }

      void set_deadline( const std::chrono::steady_clock::time_point deadline ) noexcept
      {
         m_deadline = ( m_deadline_limit && ( deadline > *m_deadline_limit ) ) ? *m_deadline_limit : deadline;
      }

      void reset_deadline() noexcept
      {
         m_deadline = m_deadline_limit;
      }

      [[nodiscard]] auto timeout() const noexcept -> std::optional< std::chrono::milliseconds >
      {
         return m_timeout;
      }

      void set_timeout( const std::chrono::milliseconds timeout ) noexcept
      {
         m_timeout = timeout;
      }

      void reset_timeout() noexcept
      {
         m_timeout = std::nullopt;
      }

      template< text_type P, text_type U, text_type A = const char* >
      [[nodiscard]] auto password( P&& passwd, U&& user, A&& algorithm = "scram-sha-256" ) -> std::string
      {
         return password_impl( internal::checked_text( passwd ).c_str(), internal::checked_text( user ).c_str(), internal::checked_text( algorithm ).c_str() );
      }

      [[nodiscard]] auto underlying_raw_ptr() noexcept -> PGconn*
      {
         return m_pgconn.get();
      }

      [[nodiscard]] auto underlying_raw_ptr() const noexcept -> const PGconn*
      {
         return m_pgconn.get();
      }
   };

}  // namespace tao::pq

#endif
