// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>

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

      static void on_ready( uv_poll_t* handle, const int status, int ) noexcept
      {
         static_cast< request* >( handle->data )->advance( status );
      }

      static void on_timeout( uv_timer_t* handle ) noexcept
      {
         static_cast< request* >( handle->data )->advance( UV_ETIMEDOUT );
      }

      void advance( const int status ) noexcept
      {
         // A connection poll can replace the socket, even on failure.
         wait.stop_watching();
         try {
            check_uv( status );
            wait.check_deadline();
            if( !tr ) {
               connect();
            }
            else {
               // libpq can check for input even on write readiness.
               tr->connection()->consume_input();
               query();
            }
         }
         catch( ... ) {
            // Never let a C++ exception escape through a libuv callback.
            error = std::current_exception();
            wait.finish();
         }
      }

      void connect()
      {
         if( !attempt ) {
            const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
            attempt.emplace( tao::pq::connection::connect_start( info ? info : "" ) );
         }

         wait.check_deadline();
         const auto connection = attempt->poll();
         if( !connection ) {
            wait.watch( attempt->interest(), on_ready );
            return;
         }

         wait.check_deadline();
         tr = connection->direct();
         tr->send( "SELECT $1::integer + $2", 19, 23 );
         query();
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
      uv_loop_t loop;
      check_uv( uv_loop_init( &loop ) );

      request op;
      const int status = uv_timer_init( &loop, &op.wait.timer );
      if( status < 0 ) {
         uv_loop_close( &loop );
         check_uv( status );
      }

      op.wait.timer.data = &op;
      // Start the deadline before the first connection attempt.
      const int started = uv_timer_start( &op.wait.timer, request::on_timeout, 10'000, 0 );
      op.advance( started );

      // Keep the request alive until all close callbacks have run.
      uv_run( &loop, UV_RUN_DEFAULT );
      check_uv( uv_loop_close( &loop ) );
      if( op.error ) {
         std::rethrow_exception( op.error );
      }

      std::cout << op.answer << '\n';
      return op.answer == 42 ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
