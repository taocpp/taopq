// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <array>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <utility>

#include <boost/asio.hpp>
#include <boost/asio/experimental/parallel_group.hpp>
#include <boost/scope/scope_exit.hpp>

#include <tao/pq.hpp>

namespace
{
   namespace asio = boost::asio;
   using clock_type = std::chrono::steady_clock;

   void check_deadline( const clock_type::time_point deadline )
   {
      if( clock_type::now() >= deadline ) {
         throw std::runtime_error( "query deadline expired" );
      }
   }

   auto wait_for_socket( const tao::pq::socket_interest interest, const clock_type::time_point deadline ) -> asio::awaitable< void >
   {
      using descriptor = asio::posix::stream_descriptor;
      using asio::experimental::make_parallel_group;
      using asio::experimental::wait_for_one;

      const auto executor = co_await asio::this_coro::executor;
      asio::steady_timer timer( executor, deadline );

      // Register afresh on every turn, even if the socket number is unchanged.
      // Release the borrowed descriptor before Asio can close libpq's socket.
      descriptor socket( executor, interest.socket );
      boost::scope::scope_exit release( [ & ] { (void)socket.release(); } );

      // The first event cancels the other waits. Only its error matters.
      boost::system::error_code error;
      if( interest.read && interest.write ) {
         auto group = make_parallel_group(
            socket.async_wait( descriptor::wait_read, asio::deferred ),
            socket.async_wait( descriptor::wait_write, asio::deferred ),
            timer.async_wait( asio::deferred ) );
         const auto [ order, read, write, timeout ] = co_await group.async_wait( wait_for_one(), asio::use_awaitable );
         error = std::array{ read, write, timeout }[ order.front() ];
      }
      else {
         const auto event = interest.read ? descriptor::wait_read : descriptor::wait_write;
         auto group = make_parallel_group(
            socket.async_wait( event, asio::deferred ),
            timer.async_wait( asio::deferred ) );
         const auto [ order, ready, timeout ] = co_await group.async_wait( wait_for_one(), asio::use_awaitable );
         error = std::array{ ready, timeout }[ order.front() ];
      }

      if( error ) {
         throw boost::system::system_error( error );
      }
      check_deadline( deadline );
   }

   auto query( const char* info ) -> asio::awaitable< int >
   {
      using namespace std::chrono_literals;
      const auto deadline = clock_type::now() + 10s;
      auto attempt = tao::pq::connection::connect_start( info );
      check_deadline( deadline );
      auto connection = attempt.poll();
      while( !connection ) {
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
      boost::asio::io_context context;
      auto result = boost::asio::co_spawn( context, query( info ? info : "" ), boost::asio::use_future );
      context.run();

      const auto answer = result.get();
      std::cout << answer << '\n';
      return answer == 42 ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
