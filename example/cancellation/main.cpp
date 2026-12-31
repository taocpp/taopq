// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

// Cancel a slow query, roll back and reuse the same PostgreSQL session.
// Cancellation uses a separate socket. Either operation can finish first.

#include "../attempt.hpp"
#include "../poll.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   auto wait_until( query_attempt& query, const pg_usec_time_t deadline ) -> bool
   {
      // Expiry leaves the attempt alive so we can request cancellation.
      while( !expired( deadline ) ) {
         if( query.poll() ) {
            return true;
         }

         const auto [ socket, read, write ] = query.interest();
         const auto ready = PQsocketPoll( socket, read, write, deadline );
         if( ready < 0 ) {
            throw std::runtime_error( "socket wait failed" );
         }
         if( ready == 0 ) {
            break;
         }
      }
      return false;
   }

   void cancel_and_drain( query_attempt& query, const pg_usec_time_t deadline )
   {
      using multiplexed::next_turn;
      using multiplexed::operation;

      check_deadline( deadline );
      auto handle = query.make_cancel_handle();
      check_deadline( deadline );
      auto cancel = handle.cancel_start();
      operation dispatch{ deadline };
      operation response{ deadline };
      std::exception_ptr error;

      while( next_turn( { &dispatch, &response } ) ) {
         if( dispatch.ready() ) {
            if( cancel.poll() ) {
               dispatch.finish();
            }
            else {
               dispatch.wait( cancel.interest() );
            }
         }

         if( !response.ready() ) {
            continue;
         }

         check_deadline( deadline );
         try {
            if( !query.poll() ) {
               response.wait( query.interest() );
               continue;
            }
         }
         catch( const sql_error& ) {
            // Finish dispatch before reporting the query error or rolling back.
            error = std::current_exception();
         }
         response.finish();
      }
      if( error ) {
         std::rethrow_exception( error );
      }
   }

   void verify_reuse( connection& c, const int pid )
   {
      const auto verification_deadline = PQgetCurrentTimeUSec() + 5'000'000;
      check_deadline( verification_deadline );
      auto query = c.execute_start( "SELECT $1::integer + $2", 19, 23 );
      const auto answer = complete( query, verification_deadline ).as< int >();

      if( ( c.backend_pid() != pid ) || ( answer != 42 ) ) {
         throw std::runtime_error( "session reuse check failed" );
      }
      std::cout << "Connection reused successfully. Result: " << answer << '\n';
   }

   auto run() -> int
   {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto setup_deadline = PQgetCurrentTimeUSec() + 10'000'000;
      check_deadline( setup_deadline );
      const auto c = complete( connection::connect_start( info ? info : "" ), setup_deadline );
      const auto pid = c->backend_pid();
      check_deadline( setup_deadline );
      const auto tr = complete( c->transaction_start(), setup_deadline );

      // Reserve five seconds for both sockets and rollback together.
      const auto execution_deadline = PQgetCurrentTimeUSec() + 1'000'000;
      const auto cleanup_deadline = execution_deadline + 5'000'000;
      bool failed = false;
      try {
         check_deadline( execution_deadline );
         auto query = tr->execute_start( "SELECT pg_sleep(30)" );
         if( !wait_until( query, execution_deadline ) ) {
            std::cout << "Execution deadline expired. Requesting cancellation.\n";
            cancel_and_drain( query, cleanup_deadline );
         }
         std::cout << "Query completed before cancellation took effect.\n";
      }
      catch( const query_canceled& e ) {
         if( !c->is_open() ) {
            throw;
         }
         std::cout << "Query cancelled (SQLSTATE " << e.sqlstate << ").\n";
      }
      catch( const sql_error& e ) {
         if( !c->is_open() ) {
            throw;
         }
         std::cerr << "SQLSTATE " << e.sqlstate << ": " << e.what() << '\n';
         failed = true;
      }

      // Never reuse the connection if dispatch, draining or rollback failed.
      check_deadline( cleanup_deadline );
      complete( tr->rollback_start(), cleanup_deadline );
      std::cout << "Transaction rolled back.\n";
      if( failed ) {
         return EXIT_FAILURE;
      }

      verify_reuse( *c, pid );
      return EXIT_SUCCESS;
   }
}  // namespace

auto main() -> int
{
   try {
      return run();
   }
   catch( const tao::pq::sql_error& e ) {
      std::cerr << "SQLSTATE " << e.sqlstate << ": " << e.what() << '\n';
      return EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
