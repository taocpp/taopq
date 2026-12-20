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
         using timeout_t = std::function< void( const connection& ) >;
         using invalidated_t = std::function< void( const connection& ) >;
         using notification_t = std::function< void( const connection&, const pq::notification& ) >;

         using send_prepare_t = std::function< void( const connection&, const char* name, const char* statement ) >;
         using send_prepare_result_t = std::function< void( const connection&, int result ) >;

         using send_query_t = std::function< void( const connection&, const char* statement, int n_params, const Oid types[], const char* const values[], const int lengths[], const int formats[] ) >;
         using send_query_result_t = std::function< void( const connection&, int result ) >;

         using send_query_prepared_t = std::function< void( const connection&, const char* statement, int n_params, const char* const values[], const int lengths[], const int formats[] ) >;
         using send_query_prepared_result_t = std::function< void( const connection&, int result ) >;

         using wait_t = std::function< void( const connection&, bool wait_for_write, std::chrono::steady_clock::time_point end ) >;

         using poll_t = std::function< void( const connection&, int socket, bool wait_for_write, int timeout_ms ) >;
         using poll_result_t = std::function< void( const connection&, int socket, poll::status status ) >;

         using is_busy_result_t = std::function< void( const connection&, int result ) >;

         using consume_input_t = std::function< void( const connection& ) >;
         using consume_input_result_t = std::function< void( const connection&, int result ) >;

         using flush_t = std::function< void( const connection& ) >;
         using flush_result_t = std::function< void( const connection&, int result ) >;

         using get_result_t = std::function< void( const connection&, std::chrono::steady_clock::time_point end ) >;
         using get_result_result_t = std::function< void( const connection&, const PGresult* ) >;

         using get_copy_data_t = std::function< void( const connection& ) >;
         using get_copy_data_result_t = std::function< void( const connection&, int result ) >;

         using put_copy_data_t = std::function< void( const connection&, std::size_t bytes ) >;
         using put_copy_data_result_t = std::function< void( const connection&, int result ) >;

         using put_copy_end_t = std::function< void( const connection&, bool abort ) >;
         using put_copy_end_result_t = std::function< void( const connection&, int result ) >;

         using cancel_t = std::function< void( const connection& ) >;
         using cancel_result_t = std::function< void( const connection&, int result ) >;

         using set_single_row_mode_t = std::function< void( const connection& ) >;
         using set_single_row_mode_result_t = std::function< void( const connection&, int result ) >;

         // Keep the logger layout independent of libpq's chunk mode support.
         using set_chunk_mode_t = std::function< void( const connection&, int rows ) >;
         using set_chunk_mode_result_t = std::function< void( const connection&, int result ) >;

         using enter_pipeline_mode_t = std::function< void( const connection& ) >;
         using enter_pipeline_mode_result_t = std::function< void( const connection&, int result ) >;

         using exit_pipeline_mode_t = std::function< void( const connection& ) >;
         using exit_pipeline_mode_result_t = std::function< void( const connection&, int result ) >;

         using pipeline_sync_t = std::function< void( const connection& ) >;
         using pipeline_sync_result_t = std::function< void( const connection&, int result ) >;

         operation< send_prepare_t, send_prepare_result_t > send_prepare;
         operation< send_query_t, send_query_result_t > send_query;
         operation< send_query_prepared_t, send_query_prepared_result_t > send_query_prepared;

         wait_t wait;

         operation< poll_t, poll_result_t > poll;

         struct
         {
            is_busy_result_t result;
         } is_busy;

         operation< consume_input_t, consume_input_result_t > consume_input;
         operation< flush_t, flush_result_t > flush;
         operation< get_result_t, get_result_result_t > get_result;
         operation< get_copy_data_t, get_copy_data_result_t > get_copy_data;
         operation< put_copy_data_t, put_copy_data_result_t > put_copy_data;
         operation< put_copy_end_t, put_copy_end_result_t > put_copy_end;
         operation< cancel_t, cancel_result_t > cancel;
         operation< set_single_row_mode_t, set_single_row_mode_result_t > set_single_row_mode;
         operation< set_chunk_mode_t, set_chunk_mode_result_t > set_chunk_mode;
         operation< enter_pipeline_mode_t, enter_pipeline_mode_result_t > enter_pipeline_mode;
         operation< exit_pipeline_mode_t, exit_pipeline_mode_result_t > exit_pipeline_mode;
         operation< pipeline_sync_t, pipeline_sync_result_t > pipeline_sync;

         timeout_t timeout;
         invalidated_t invalidated;
         notification_t notification;

      } connection;

      struct transaction_t
      {
         using commit_rolled_back_t = std::function< void( const transaction& ) >;

         // check std::current_exception() for more information
         using destructor_rollback_failed_t = std::function< void( const transaction& ) >;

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
         using operation = log::operation< std::function< void( const pq::connection&, Args... ) >, std::function< void( const pq::connection&, Result ) > >;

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
