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

   private:
      template< typename Signature >
      struct connection_operation_traits;

      template< typename Result, typename... Args >
      struct connection_operation_traits< Result( Args... ) >
      {
         using type = operation< connection_callback< Args... >, connection_callback< Result > >;
      };

   public:
      // The signature describes the observed operation. Both callbacks receive
      // the connection first, followed by the arguments (before) or return value (result).
      template< typename Signature >
      using connection_operation = typename connection_operation_traits< Signature >::type;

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

         using notification_t = connection_callback< const pq::notification& >;

         using send_prepare_t = std::function< void( const connection&, const char* name, const char* statement ) >;

         using send_query_t = std::function< void( const connection&, const char* statement, int n_params, const Oid types[], const char* const values[], const int lengths[], const int formats[] ) >;

         using send_query_prepared_t = std::function< void( const connection&, const char* statement, int n_params, const char* const values[], const int lengths[], const int formats[] ) >;

         using wait_t = std::function< void( const connection&, bool wait_for_write, std::chrono::steady_clock::time_point end ) >;

         using poll_t = std::function< void( const connection&, int socket, bool wait_for_write, int timeout_ms ) >;
         using poll_result_t = std::function< void( const connection&, int socket, poll::status status ) >;

         operation< send_prepare_t, int_result_t > send_prepare;
         operation< send_query_t, int_result_t > send_query;
         operation< send_query_prepared_t, int_result_t > send_query_prepared;

         wait_t wait;

         operation< poll_t, poll_result_t > poll;

         connection_operation< int() > is_busy;
         connection_operation< int() > consume_input;
         connection_operation< int() > flush;
         connection_operation< const PGresult*( std::chrono::steady_clock::time_point end ) > get_result;
         connection_operation< int() > get_copy_data;
         connection_operation< int( std::size_t bytes ) > put_copy_data;
         connection_operation< int( bool abort ) > put_copy_end;
         connection_operation< int() > cancel;
         connection_operation< int() > set_single_row_mode;
         // Keep the logger layout independent of libpq's chunk mode support.
         connection_operation< int( int rows ) > set_chunk_mode;
         connection_operation< int() > enter_pipeline_mode;
         connection_operation< int() > exit_pipeline_mode;
         connection_operation< int() > pipeline_sync;

         callback_t timeout;
         callback_t invalidated;
         notification_t notification;

      } connection;

      struct transaction_t
      {
         using callback_t = std::function< void( const transaction& ) >;

         callback_t destructor_rollback_failed;  // inspect std::current_exception()
         callback_t commit_rolled_back;

      } transaction;

      struct pipeline_t
      {
         std::function< void( const pq::pipeline& ) > destructor_finish_failed;

      } pipeline;

      struct table_reader_t
      {
         std::function< void( const pq::table_reader& ) > destructor_cleanup_failed;

      } table_reader;

      struct table_writer_t
      {
         std::function< void( const pq::table_writer& ) > destructor_cleanup_failed;

      } table_writer;

      struct large_object_t
      {
         connection_operation< oid( oid requested ) > create;
         connection_operation< int( oid id ) > remove;
         connection_operation< oid( oid requested ) > import_file;
         connection_operation< int( oid id ) > export_file;
         connection_operation< int( oid id, std::ios_base::openmode mode ) > open;
         connection_operation< int( int fd ) > close;
         connection_operation< int( int fd, std::size_t bytes ) > read;
         connection_operation< int( int fd, std::size_t bytes ) > write;
         connection_operation< int( int fd, std::int64_t size ) > resize;
         connection_operation< std::int64_t( int fd, std::int64_t offset, std::ios_base::seekdir whence ) > seek;
         connection_operation< std::int64_t( int fd ) > tell;

         std::function< void( const pq::large_object& ) > destructor_close_failed;

      } large_object;
   };

}  // namespace tao::pq

#endif
