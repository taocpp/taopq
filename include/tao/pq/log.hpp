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
      struct connection_pool_t
      {
         using create_t = std::function< void( const pq::connection_pool& ) >;
         using connection_event_t = std::function< void( const pq::connection_pool&, const pq::connection& ) >;

         struct : create_t
         {
            connection_event_t result;
            using create_t::operator=;
         } create;

         create_t create_failed;  // inspect std::current_exception()
         connection_event_t borrow;
         connection_event_t release;
         connection_event_t discard;

      } connection_pool;

      struct connection_t
      {
         using timeout_t = std::function< void( connection& ) >;
         using invalidated_t = std::function< void( connection& ) >;
         using notification_t = std::function< void( connection&, const pq::notification& ) >;

         using send_prepare_t = std::function< void( connection&, const char* name, const char* statement ) >;
         using send_prepare_result_t = std::function< void( connection&, int result ) >;

         using send_query_t = std::function< void( connection&, const char* statement, int n_params, const Oid types[], const char* const values[], const int lengths[], const int formats[] ) >;
         using send_query_result_t = std::function< void( connection&, int result ) >;

         using send_query_prepared_t = std::function< void( connection&, const char* statement, int n_params, const char* const values[], const int lengths[], const int formats[] ) >;
         using send_query_prepared_result_t = std::function< void( connection&, int result ) >;

         using wait_t = std::function< void( connection&, bool wait_for_write, std::chrono::steady_clock::time_point end ) >;

         using poll_t = std::function< void( connection&, int socket, bool wait_for_write, int timeout_ms ) >;
         using poll_result_t = std::function< void( connection&, int socket, poll::status status ) >;

         using is_busy_result_t = std::function< void( const connection&, int result ) >;

         using consume_input_t = std::function< void( connection& ) >;
         using consume_input_result_t = std::function< void( connection&, int result ) >;

         using flush_t = std::function< void( connection& ) >;
         using flush_result_t = std::function< void( connection&, int result ) >;

         using get_result_t = std::function< void( connection&, std::chrono::steady_clock::time_point end ) >;
         using get_result_result_t = std::function< void( connection&, PGresult* ) >;

         using get_copy_data_t = std::function< void( connection& ) >;
         using get_copy_data_result_t = std::function< void( connection&, int result ) >;

         using put_copy_data_t = std::function< void( connection&, std::size_t bytes ) >;
         using put_copy_data_result_t = std::function< void( connection&, int result ) >;

         using put_copy_end_t = std::function< void( connection&, bool abort ) >;
         using put_copy_end_result_t = std::function< void( connection&, int result ) >;

         using cancel_t = std::function< void( connection& ) >;
         using cancel_result_t = std::function< void( connection&, int result ) >;

         using set_single_row_mode_t = std::function< void( connection& ) >;
         using set_single_row_mode_result_t = std::function< void( connection&, int result ) >;

#if defined( LIBPQ_HAS_CHUNK_MODE )
         using set_chunk_mode_t = std::function< void( connection&, int rows ) >;
         using set_chunk_mode_result_t = std::function< void( connection&, int result ) >;
#endif

         using enter_pipeline_mode_t = std::function< void( connection& ) >;
         using enter_pipeline_mode_result_t = std::function< void( connection&, int result ) >;

         using exit_pipeline_mode_t = std::function< void( connection& ) >;
         using exit_pipeline_mode_result_t = std::function< void( connection&, int result ) >;

         using pipeline_sync_t = std::function< void( connection& ) >;
         using pipeline_sync_result_t = std::function< void( connection&, int result ) >;

         struct : send_prepare_t
         {
            send_prepare_result_t result;
            using send_prepare_t::operator=;
         } send_prepare;

         struct : send_query_t
         {
            send_query_result_t result;
            using send_query_t::operator=;
         } send_query;

         struct : send_query_prepared_t
         {
            send_query_prepared_result_t result;
            using send_query_prepared_t::operator=;
         } send_query_prepared;

         wait_t wait;

         struct : poll_t
         {
            poll_result_t result;
            using poll_t::operator=;
         } poll;

         struct
         {
            is_busy_result_t result;
         } is_busy;

         struct : consume_input_t
         {
            consume_input_result_t result;
            using consume_input_t::operator=;
         } consume_input;

         struct : flush_t
         {
            flush_result_t result;
            using flush_t::operator=;
         } flush;

         struct : get_result_t
         {
            get_result_result_t result;
            using get_result_t::operator=;
         } get_result;

         struct : get_copy_data_t
         {
            get_copy_data_result_t result;
            using get_copy_data_t::operator=;
         } get_copy_data;

         struct : put_copy_data_t
         {
            put_copy_data_result_t result;
            using put_copy_data_t::operator=;
         } put_copy_data;

         struct : put_copy_end_t
         {
            put_copy_end_result_t result;
            using put_copy_end_t::operator=;
         } put_copy_end;

         struct : cancel_t
         {
            cancel_result_t result;
            using cancel_t::operator=;
         } cancel;

         struct : set_single_row_mode_t
         {
            set_single_row_mode_result_t result;
            using set_single_row_mode_t::operator=;
         } set_single_row_mode;

#if defined( LIBPQ_HAS_CHUNK_MODE )
         struct : set_chunk_mode_t
         {
            set_chunk_mode_result_t result;
            using set_chunk_mode_t::operator=;
         } set_chunk_mode;
#endif

         struct : enter_pipeline_mode_t
         {
            enter_pipeline_mode_result_t result;
            using enter_pipeline_mode_t::operator=;
         } enter_pipeline_mode;

         struct : exit_pipeline_mode_t
         {
            exit_pipeline_mode_result_t result;
            using exit_pipeline_mode_t::operator=;
         } exit_pipeline_mode;

         struct : pipeline_sync_t
         {
            pipeline_sync_result_t result;
            using pipeline_sync_t::operator=;
         } pipeline_sync;

         timeout_t timeout;
         invalidated_t invalidated;
         notification_t notification;

      } connection;

      struct transaction_t
      {
         using commit_rolled_back_t = std::function< void( transaction& ) >;

         // check std::current_exception() for more information
         using destructor_rollback_failed_t = std::function< void( transaction& ) >;

         destructor_rollback_failed_t destructor_rollback_failed;
         commit_rolled_back_t commit_rolled_back;

      } transaction;

      struct pipeline_t
      {
         using destructor_finish_failed_t = std::function< void( pq::pipeline& ) >;

         destructor_finish_failed_t destructor_finish_failed;

      } pipeline;

      struct table_reader_t
      {
         using destructor_cleanup_failed_t = std::function< void( pq::table_reader& ) >;

         destructor_cleanup_failed_t destructor_cleanup_failed;

      } table_reader;

      struct table_writer_t
      {
         using destructor_cleanup_failed_t = std::function< void( pq::table_writer& ) >;

         destructor_cleanup_failed_t destructor_cleanup_failed;

      } table_writer;

      struct large_object_t
      {
         template< typename Result, typename... Args >
         struct operation
            : std::function< void( pq::connection&, Args... ) >
         {
            std::function< void( pq::connection&, Result ) > result;
            using std::function< void( pq::connection&, Args... ) >::operator=;
         };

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

         using destructor_close_failed_t = std::function< void( pq::large_object& ) >;
         destructor_close_failed_t destructor_close_failed;

      } large_object;
   };

   namespace internal
   {
      template< typename Callback, typename... Args >
      void invoke_log( const Callback& callback, Args&&... args ) noexcept
      {
         if( callback ) {
            try {
               callback( std::forward< Args >( args )... );
            }
            catch( ... ) {  // NOLINT(bugprone-empty-catch)
               // A logging failure must not change the outcome of an operation.
            }
         }
      }

   }  // namespace internal

}  // namespace tao::pq

#endif
