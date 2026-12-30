// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>

#include <uv.h>

#include <tao/pq.hpp>

namespace
{
   struct request
   {
      socket_wait wait;
      std::optional< tao::pq::connection_attempt > attempt;
      std::shared_ptr< tao::pq::transaction > tr;
      std::exception_ptr error;
      int answer = 0;

      auto run( const char* info ) -> int
      {
         if( attempt || error ) {
            throw std::logic_error( "a request can only run once" );
         }

         uv_loop_t loop;
         check_uv( "uv_loop_init", uv_loop_init( &loop ) );
         const int status = uv_timer_init( &loop, &wait.timer );
         if( status < 0 ) {
            uv_loop_close( &loop );
            check_uv( "uv_timer_init", status );
         }

         wait.timer.data = this;
         try {
            // One deadline covers both connecting and running the query.
            check_uv( "uv_timer_start", uv_timer_start( &wait.timer, on_timeout, 10'000, 0 ) );
            wait.check_deadline();
            attempt.emplace( tao::pq::connection::connect_start( info ) );
            advance();
         }
         catch( ... ) {
            fail();
         }

         // Drain close callbacks even if startup failed before the first wait.
         uv_run( &loop, UV_RUN_DEFAULT );
         check_uv( "uv_loop_close", uv_loop_close( &loop ) );
         if( error ) {
            std::rethrow_exception( error );
         }
         return answer;
      }

      void fail() noexcept
      {
         error = std::current_exception();
         wait.finish();
      }

      static void on_ready( uv_poll_t* handle, const int status, int ) noexcept
      {
         static_cast< request* >( handle->data )->advance( status );
      }

      static void on_timeout( uv_timer_t* handle ) noexcept
      {
         // Use the same deadline check as a socket callback.
         static_cast< request* >( handle->data )->advance();
      }

      void advance( const int status = 0 ) noexcept
      {
         // A connection poll can replace the socket, even on failure.
         wait.stop_watching();
         try {
            check_uv( "uv_poll callback", status );
            wait.check_deadline();

            if( tr ) {
               // libpq can check for input even on write readiness.
               tr->connection()->consume_input();
            }
            else if( !connect() ) {
               return;
            }

            query();
         }
         catch( ... ) {
            // Never let a C++ exception escape through a libuv callback.
            fail();
         }
      }

      auto connect() -> bool
      {
         const auto connection = attempt->poll();
         if( !connection ) {
            wait.watch( attempt->interest(), on_ready );
            return false;
         }

         wait.check_deadline();
         tr = connection->direct();
         tr->send( "SELECT $1::integer + $2", 19, 23 );
         return true;
      }

      void query()
      {
         wait.check_deadline();
         auto& connection = *tr->connection();
         const bool write = !connection.try_flush();

         // Check buffered input before waiting, including on the first turn.
         if( auto result = tr->try_get_result() ) {
            answer = result->as< int >();
            wait.finish();
         }
         else {
            wait.watch( { connection.socket(), true, write }, on_ready );
         }
      }
   };
}  // namespace

auto main() -> int
{
   try {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      request op;
      const auto answer = op.run( info ? info : "" );

      std::cout << answer << '\n';
      return ( answer == 42 ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
