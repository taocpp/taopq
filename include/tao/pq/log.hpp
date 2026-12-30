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
#include <optional>

#include <libpq-fe.h>

#include <tao/pq/oid.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   class connection;
   class connection_pool;
   class large_object;
   struct notice;
   class notification;
   class pipeline;
   class table_reader;
   class table_writer;
   class transaction;

   // Logging is observational. Exceptions from individual callbacks are ignored.
   struct log
   {
      template< typename B, typename A >
      struct operation
      {
         B before;
         A result;
      };

   private:
      template< typename S >
      struct connection_callback_traits;

      template< typename... As >
      struct connection_callback_traits< void( As... ) >
      {
         using type = std::function< void( const pq::connection&, As... ) >;
      };

   public:
      // The observed connection is implicit in the callback signature.
      template< typename S >
      using connection_callback = typename connection_callback_traits< S >::type;

   private:
      template< typename S >
      struct connection_operation_traits;

      template< typename R, typename... As >
      struct connection_operation_traits< R( As... ) >
      {
         using type = operation< connection_callback< void( As... ) >, connection_callback< void( R ) > >;
      };

   public:
      // The signature describes the observed operation. Both callbacks receive
      // the connection first, followed by the arguments (before) or return value (result).
      template< typename S >
      using connection_operation = typename connection_operation_traits< S >::type;

      struct connection_pool_t
      {
         using create_t = std::function< void( const pq::connection_pool& ) >;
         using connection_event_t = std::function< void( const pq::connection_pool&, const pq::connection& ) >;

         operation< create_t, connection_event_t > create;

         create_t create_failed;  // inspect std::current_exception()
         connection_event_t borrow;
         connection_event_t release;
         connection_event_t discard;
         connection_event_t validation_failed;  // inspect std::current_exception()
         create_t on_change_failed;             // inspect std::current_exception()
         create_t create_abandoned;

         operation< connection_event_t, connection_event_t > reset;
         create_t reset_failed;  // inspect std::current_exception()
         create_t reset_abandoned;

      } connection_pool;

      struct connection_t
      {
         connection_operation< int( const char* name, const char* statement ) > send_prepare;
         connection_operation< int( const char* name ) > send_describe_prepared;
         connection_operation< int( const char* name ) > send_close_prepared;
         connection_operation< int( const char* statement, int n_params, const Oid types[], const char* const values[], const int lengths[], const int formats[] ) > send_query;
         connection_operation< int( const char* statement, int n_params, const char* const values[], const int lengths[], const int formats[] ) > send_query_prepared;

         connection_callback< void( socket_interest interest, std::chrono::steady_clock::time_point end ) > wait;

         operation< connection_callback< void( socket_interest interest, std::optional< std::chrono::milliseconds > timeout ) >,
                    connection_callback< void( socket_interest interest, poll::status status ) > >
            poll;

         connection_operation< int() > is_busy;
         connection_operation< int() > consume_input;
         connection_operation< int() > flush;
         connection_operation< const PGresult*( std::chrono::steady_clock::time_point end ) > get_result;
         connection_operation< int() > get_copy_data;
         connection_operation< int( std::size_t bytes ) > put_copy_data;
         connection_operation< int( bool abort ) > put_copy_end;
         connection_operation< int() > cancel;
         connection_operation< int() > set_single_row_mode;
         connection_operation< int( int rows ) > set_chunk_mode;
         connection_operation< int() > enter_pipeline_mode;
         connection_operation< int() > exit_pipeline_mode;
         connection_operation< int() > send_flush_request;
         connection_operation< int() > pipeline_sync;

         connection_callback< void() > timeout;
         connection_callback< void() > invalidated;
         connection_callback< void( const pq::notification& notification ) > notification;
         connection_callback< void( const pq::notice& ) > notice;

      } connection;

      struct transaction_t
      {
         using callback_t = std::function< void( const transaction& ) >;

         callback_t destructor_rollback_failed;  // inspect std::current_exception()
         callback_t commit_rolled_back;
         callback_t commit_outcome_unknown;  // inspect std::current_exception()
         callback_t commit_cleanup_failed;   // inspect std::current_exception()
         callback_t abandoned;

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
