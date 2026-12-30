// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>

#include <boost/asio.hpp>

#include <tao/pq.hpp>

namespace
{
   auto query( const char* info ) -> asio::awaitable< int >
   {
      using namespace std::chrono_literals;
      const auto deadline = clock_type::now() + 10s;
      auto attempt = tao::pq::connection::connect_start( info );
      check_deadline( deadline );
      auto connection = attempt.poll();
      while( !connection ) {
         // Both the socket and the requested events can change after each poll.
         co_await wait_for_socket( attempt.interest(), deadline );
         connection = attempt.poll();
      }

      check_deadline( deadline );
      const auto tr = connection->direct();
      tr->send( "SELECT $1::integer + $2", 19, 23 );

      while( true ) {
         check_deadline( deadline );
         const bool write = !connection->try_flush();

         // A result may already be buffered, even on the first turn.
         if( auto result = tr->try_get_result() ) {
            co_return result->as< int >();
         }

         co_await wait_for_socket( { connection->socket(), true, write }, deadline );

         // libpq can safely check for input even on write readiness.
         connection->consume_input();
      }
   }
}  // namespace

auto main() -> int
{
   try {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      asio::io_context context;
      auto result = asio::co_spawn( context, query( info ? info : "" ), asio::use_future );

      // Drive the coroutine before calling get(), which would otherwise block.
      context.run();

      const auto answer = result.get();
      std::cout << answer << '\n';
      return ( answer == 42 ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
