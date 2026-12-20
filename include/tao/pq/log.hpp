// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_LOG_HPP
#define TAO_PQ_LOG_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ios>
#include <memory>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/oid.hpp>
#include <tao/pq/poll.hpp>

namespace tao::pq
{
   class connection;
   class connection_pool;
   class large_object;
   class notification;
   class pipeline;
   class table_reader;
   class table_writer;
   class transaction;

   // Logging is observational. Exceptions from individual callbacks are ignored.
   struct log
   {
      template< typename Before, typename After >
      struct operation
      {
         Before before;
         After result;
      };

      template< typename... Args >
      using connection_callback = std::function< void( const pq::connection&, Args... ) >;

      template< typename Result, typename... Args >
      using connection_operation = operation< connection_callback< Args... >, connection_callback< Result > >;

      struct connection_pool_t
      {
         using create_t = std::function< void( const pq::connection_pool& ) >;
         using connection_event_t = std::function< void( const pq::connection_pool&, const pq::connection& ) >;

         operation< create_t, connection_event_t > create;

         create_t create_failed;  // inspect std::current_exception()
         connection_event_t borrow;
         connection_event_t release;
         connection_event_t discard;

      } connection_pool;

      struct connection_t
      {
         using callback_t = connection_callback<>;
         using int_result_t = connection_callback< int >;
         using simple_operation_t = connection_operation< int >;

         using timeout_t = callback_t;
         using invalidated_t = callback_t;
         using notification_t = connection_callback< const pq::notification& >;

         using send_prepare_t = std::function< void( const connection&, const char* name, const char* statement ) >;
         using send_prepare_result_t = int_result_t;

         using send_query_t = std::function< void( const connection&, const char* statement, int n_params, const Oid types[], const char* const values[], const int lengths[], const int formats[] ) >;
         using send_query_result_t = int_result_t;

         using send_query_prepared_t = std::function< void( const connection&, const char* statement, int n_params, const char* const values[], const int lengths[], const int formats[] ) >;
         using send_query_prepared_result_t = int_result_t;

         using wait_t = std::function< void( const connection&, bool wait_for_write, std::chrono::steady_clock::time_point end ) >;

         using poll_t = std::function< void( const connection&, int socket, bool wait_for_write, int timeout_ms ) >;
         using poll_result_t = std::function< void( const connection&, int socket, poll::status status ) >;

         using is_busy_result_t = int_result_t;
         using get_result_t = std::function< void( const connection&, std::chrono::steady_clock::time_point end ) >;
         using get_result_result_t = connection_callback< const PGresult* >;

         operation< send_prepare_t, send_prepare_result_t > send_prepare;
         operation< send_query_t, send_query_result_t > send_query;
         operation< send_query_prepared_t, send_query_prepared_result_t > send_query_prepared;

         wait_t wait;

         operation< poll_t, poll_result_t > poll;

         struct
         {
            is_busy_result_t result;
         } is_busy;

         simple_operation_t consume_input;
         simple_operation_t flush;
         operation< get_result_t, get_result_result_t > get_result;
         simple_operation_t get_copy_data;
         connection_operation< int, std::size_t > put_copy_data;
         connection_operation< int, bool > put_copy_end;
         simple_operation_t cancel;
         simple_operation_t set_single_row_mode;
         // Keep the logger layout independent of libpq's chunk mode support.
         connection_operation< int, int > set_chunk_mode;
         simple_operation_t enter_pipeline_mode;
         simple_operation_t exit_pipeline_mode;
         simple_operation_t pipeline_sync;

         timeout_t timeout;
         invalidated_t invalidated;
         notification_t notification;

         // Preserve the per-operation callback names for existing callers.
         using consume_input_t = callback_t;
         using consume_input_result_t = int_result_t;
         using flush_t = callback_t;
         using flush_result_t = int_result_t;
         using get_copy_data_t = callback_t;
         using get_copy_data_result_t = int_result_t;
         using put_copy_data_t = decltype( put_copy_data.before );
         using put_copy_data_result_t = int_result_t;
         using put_copy_end_t = decltype( put_copy_end.before );
         using put_copy_end_result_t = int_result_t;
         using cancel_t = callback_t;
         using cancel_result_t = int_result_t;
         using set_single_row_mode_t = callback_t;
         using set_single_row_mode_result_t = int_result_t;
         using set_chunk_mode_t = decltype( set_chunk_mode.before );
         using set_chunk_mode_result_t = int_result_t;
         using enter_pipeline_mode_t = callback_t;
         using enter_pipeline_mode_result_t = int_result_t;
         using exit_pipeline_mode_t = callback_t;
         using exit_pipeline_mode_result_t = int_result_t;
         using pipeline_sync_t = callback_t;
         using pipeline_sync_result_t = int_result_t;

      } connection;

      struct transaction_t
      {
         using callback_t = std::function< void( const transaction& ) >;
         using commit_rolled_back_t = callback_t;

         // check std::current_exception() for more information
         using destructor_rollback_failed_t = callback_t;

         destructor_rollback_failed_t destructor_rollback_failed;
         commit_rolled_back_t commit_rolled_back;

      } transaction;

      struct pipeline_t
      {
         using destructor_finish_failed_t = std::function< void( const pq::pipeline& ) >;

         destructor_finish_failed_t destructor_finish_failed;

      } pipeline;

      struct table_reader_t
      {
         using destructor_cleanup_failed_t = std::function< void( const pq::table_reader& ) >;

         destructor_cleanup_failed_t destructor_cleanup_failed;

      } table_reader;

      struct table_writer_t
      {
         using destructor_cleanup_failed_t = std::function< void( const pq::table_writer& ) >;

         destructor_cleanup_failed_t destructor_cleanup_failed;

      } table_writer;

      struct large_object_t
      {
         template< typename Result, typename... Args >
         using operation = log::connection_operation< Result, Args... >;

         operation< oid, oid > create;
         operation< int, oid > remove;
         operation< oid, oid > import_file;
         operation< int, oid > export_file;
         operation< int, oid, std::ios_base::openmode > open;
         operation< int, int > close;
         operation< int, int, std::size_t > read;
         operation< int, int, std::size_t > write;
         operation< int, int, std::int64_t > resize;
         operation< std::int64_t, int, std::int64_t, std::ios_base::seekdir > seek;
         operation< std::int64_t, int > tell;

         using destructor_close_failed_t = std::function< void( const pq::large_object& ) >;
         destructor_close_failed_t destructor_close_failed;

      } large_object;
   };

   namespace internal
   {
      // Stack-local entries keep recursion checks allocation-free during cleanup.
      struct log_frame
      {
         const void* callback;
         const void* object;
         const log_frame* previous;
      };

      inline thread_local const log_frame* active_log_frame = nullptr;

      template< typename Callback, typename Object, typename... Args >
      void invoke_log( const Callback& callback, const Object& object, Args&&... args ) noexcept
      {
         if( !callback ) {
            return;
         }
         const log_frame frame{ std::addressof( callback ), std::addressof( object ), active_log_frame };
         for( auto* p = frame.previous; p; p = p->previous ) {
            if( p->callback == frame.callback && p->object == frame.object ) {
               return;
            }
         }
         active_log_frame = &frame;
         try {
            callback( object, std::forward< Args >( args )... );
         }
         catch( ... ) {  // NOLINT(bugprone-empty-catch)
            // A logging failure must not change the outcome of an operation.
         }
         active_log_frame = frame.previous;
      }

      // Keep the selected group alive even if a callback replaces the logger.
      template< typename Group >
      class log_dispatch
      {
         std::shared_ptr< const Group > m_events;

      public:
         log_dispatch( const std::shared_ptr< const log >& logger, Group log::* group ) noexcept
            : m_events( logger, logger ? &( logger.get()->*group ) : nullptr )
         {}

         template< typename Event, typename... Args >
         void invoke( Event Group::* event, Args&&... args ) const noexcept
         {
            if( m_events ) {
               invoke_log( m_events.get()->*event, std::forward< Args >( args )... );
            }
         }

         template< typename Event, typename... Args >
         void before( Event Group::* event, Args&&... args ) const noexcept
         {
            if( m_events ) {
               invoke_log( ( m_events.get()->*event ).before, std::forward< Args >( args )... );
            }
         }

         template< typename Event, typename... Args >
         void result( Event Group::* event, Args&&... args ) const noexcept
         {
            if( m_events ) {
               invoke_log( ( m_events.get()->*event ).result, std::forward< Args >( args )... );
            }
         }

         template< typename Event, typename Object, typename F, typename... Args >
         auto call( Event Group::* event, Object& object, F&& f, Args&&... args ) const
         {
            before( event, object, std::forward< Args >( args )... );
            const auto value = std::forward< F >( f )();
            result( event, object, value );
            return value;
         }
      };

      [[nodiscard]] inline auto connection_log( const std::shared_ptr< const log >& logger ) noexcept
      {
         return log_dispatch( logger, &log::connection );
      }

   }  // namespace internal

}  // namespace tao::pq

#endif
