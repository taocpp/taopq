// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../attempt.hpp"
#include "../connection_info.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   auto query( tao::pq::transaction& tr, const tao::pq::prepared& id, const pg_usec_time_t deadline ) -> int
   {
      auto& c = *tr.connection();
      tr.send( id, 19, 23 );
      while( true ) {
         const bool write = c.flush();
         // Check libpq's buffered input before waiting, including on the first turn.
         if( auto result = tr.try_get_result() ) {
            return result->as< int >();
         }
         // Resume on either event. A persistent edge alone can miss unread data.
         wait_for_socket( { c.socket(), true, write }, deadline );
         // PQsocketPoll does not identify which direction was ready.
         // consume_input() is safe even if only writing was possible.
         c.consume_input();
      }
   }

   void finish( tao::pq::connection& c, tao::pq::transaction_finish_attempt attempt, const pg_usec_time_t deadline )
   {
      while( !attempt.poll() ) {
         try {
            wait_for_socket( attempt.interest(), deadline );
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
      const auto tr = complete( c.transaction_start(), deadline );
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
               c.close();  // Discard the session and preserve the original error.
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
      const auto pid = complete( pool->connection_start(), deadline )->backend_pid();
      const auto connection = complete( pool->connection_start(), deadline );
      if( connection->backend_pid() != pid ) {
         throw std::runtime_error( "expected an idle connection" );
      }
      const auto id = complete( connection->prepare_start( "sum_int", "SELECT $1::integer + $2::integer" ), deadline );
      const auto description = complete( connection->describe_start( id ), deadline );
      if( description.parameters() != 2 || description.columns() != 1 || description.type( 0 ) != tao::pq::oid::int4 ) {
         throw std::runtime_error( "unexpected prepared statement metadata" );
      }
      const auto answer = run_query( *connection, id, deadline );
      complete( connection->deallocate_start( id ), deadline );
      std::cout << answer << '\n';
      return answer == 42 ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
