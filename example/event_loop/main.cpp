// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../connection_info.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   // In a larger event loop, register these interests and a timer instead.
   void wait_for_socket( const int socket, const bool read, const bool write, const pg_usec_time_t deadline )
   {
      const auto ready = PQsocketPoll( socket, read, write, deadline );
      if( ready < 0 ) {
         throw std::runtime_error( "socket wait failed" );
      }
      if( ready == 0 || PQgetCurrentTimeUSec() >= deadline ) {
         throw std::runtime_error( "deadline expired" );
      }
   }

   auto checkout( tao::pq::connection_pool& pool, const pg_usec_time_t deadline ) -> std::shared_ptr< tao::pq::connection >
   {
      auto attempt = pool.connection_start();
      while( true ) {
         if( auto c = attempt.poll() ) {
            return c;
         }
         const bool write = attempt.wait_for_write();
         wait_for_socket( attempt.socket(), !write, write, deadline );
      }
   }

   auto query( tao::pq::transaction& tr, const tao::pq::prepared& id, const pg_usec_time_t deadline ) -> int
   {
      auto& c = *tr.connection();
      tr.send( id, 19, 23 );
      while( true ) {
         const bool write = c.flush();
         if( auto result = tr.try_get_result() ) {
            return result->as< int >();
         }
         // Always watch for input, even while the output buffer is full.
         wait_for_socket( c.socket(), true, write, deadline );
         // PQsocketPoll does not identify which direction was ready.
         // consume_input() is safe even if only writing was possible.
         c.consume_input();
      }
   }

   auto read_prepared_response( auto attempt, const pg_usec_time_t deadline )
   {
      while( true ) {
         if( auto value = attempt.poll() ) {
            return std::move( *value );
         }
         wait_for_socket( attempt.socket(), true, attempt.wait_for_write(), deadline );
      }
   }

   void finish( tao::pq::connection& c, tao::pq::transaction_finish_attempt attempt, const pg_usec_time_t deadline )
   {
      while( !attempt.poll() ) {
         try {
            wait_for_socket( attempt.socket(), true, attempt.wait_for_write(), deadline );
         }
         catch( ... ) {
            // Give the attempt a chance to report a confirmed or uncertain COMMIT.
            c.close();
            (void)attempt.poll();
            return;
         }
      }
   }

   auto run_query( tao::pq::connection& c, const tao::pq::prepared& id, const pg_usec_time_t deadline ) -> int
   {
      auto start = c.transaction_start();
      std::shared_ptr< tao::pq::transaction > tr;
      while( !( tr = start.poll() ) ) {
         wait_for_socket( start.socket(), true, start.wait_for_write(), deadline );
      }
      try {
         const auto answer = query( *tr, id, deadline );
         finish( c, tr->commit_start(), deadline );
         return answer;
      }
      catch( ... ) {
         // A completed commit attempt has already released the transaction.
         if( tr->connection() && c.is_open() ) {
            try {
               finish( c, tr->rollback_start(), deadline );
            }
            catch( ... ) {
               c.close();  // Avoid destructor rollback and preserve the original error.
            }
         }
         throw;
      }
   }
}  // namespace

auto main() -> int
{
   try {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      const auto pool = tao::pq::connection_pool::create( connection_info(), { .max_connections = 1 } );
      // Release the first checkout at the end of the expression, then reuse it.
      const auto pid = checkout( *pool, deadline )->backend_pid();
      const auto connection = checkout( *pool, deadline );
      if( connection->backend_pid() != pid ) {
         throw std::runtime_error( "expected an idle connection" );
      }
      const auto id = read_prepared_response( connection->prepare_start( "sum_int", "SELECT $1::integer + $2::integer" ), deadline );
      const auto description = read_prepared_response( connection->describe_start( id ), deadline );
      if( description.parameters() != 2 || description.columns() != 1 || description.type( 0 ) != tao::pq::oid::int4 ) {
         throw std::runtime_error( "unexpected prepared statement metadata" );
      }
      const auto answer = run_query( *connection, id, deadline );
      auto close = connection->deallocate_start( id );
      while( !close.poll() ) {
         wait_for_socket( close.socket(), true, close.wait_for_write(), deadline );
      }
      std::cout << answer << '\n';
      return answer == 42 ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
