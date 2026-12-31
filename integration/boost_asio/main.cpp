// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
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
   // Both attempts can finish immediately or request another socket wait.
   auto complete( auto attempt, const clock_type::time_point deadline ) -> asio::awaitable< decltype( attempt.poll() ) >
   {
      while( true ) {
         check_deadline( deadline );
         if( auto value = attempt.poll() ) {
            co_return value;
         }
         // The socket and requested events can change after each poll.
         co_await wait_for_socket( attempt.interest(), deadline );
      }
   }

   auto query( const char* info ) -> asio::awaitable< int >
   {
      using namespace std::chrono_literals;
      const auto deadline = clock_type::now() + 10s;
      const auto connection = co_await complete( tao::pq::connection::connect_start( info ), deadline );

      check_deadline( deadline );
      const auto result = co_await complete( connection->execute_start( "SELECT $1::integer + $2", 19, 23 ), deadline );
      co_return result->as< int >();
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
   catch( const tao::pq::sql_error& e ) {
      std::cerr << "SQLSTATE " << e.sqlstate << ": " << e.what() << '\n';
      return EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
