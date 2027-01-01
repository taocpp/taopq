// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

#include <boost/asio.hpp>
#include <boost/asio/experimental/parallel_group.hpp>

#include <tao/pq.hpp>
#include <tao/pq/experimental/boost_asio.hpp>

namespace
{
   using clock_type = std::chrono::steady_clock;

   void check_deadline( const clock_type::time_point deadline )
   {
      if( clock_type::now() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   // One poll can finish connecting and submit the query before the timer runs.
   auto query( std::string info, const clock_type::time_point deadline ) -> tao::pq::task< int >
   {
      check_deadline( deadline );
      const auto c = co_await tao::pq::connection::connect_start( info );
      check_deadline( deadline );
      const auto r = co_await c->execute_start( "SELECT $1::integer + $2", 19, 23 );
      co_return r.as< int >();
   }

   namespace asio = boost::asio;

   auto run( tao::pq::task< int > op ) -> asio::awaitable< int >
   {
      co_return co_await std::move( op );
   }

   auto request( std::string info ) -> asio::awaitable< int >
   {
      using namespace std::chrono_literals;
      const auto executor = co_await asio::this_coro::executor;
      const auto deadline = clock_type::now() + 10s;
      asio::steady_timer timer( executor, deadline );

      // Cancel the other operation on the first completion, including failure.
      auto group = asio::experimental::make_parallel_group(
         asio::co_spawn( executor, run( query( std::move( info ), deadline ) ), asio::deferred ),
         timer.async_wait( asio::deferred ) );
      const auto [ order, failure, answer, error ] = co_await group.async_wait( asio::experimental::wait_for_one(), asio::use_awaitable );
      if( order.front() == 0 ) {
         if( failure ) {
            std::rethrow_exception( failure );
         }
      }
      else if( error ) {
         throw boost::system::system_error( error );
      }
      check_deadline( deadline );
      co_return answer;
   }
}  // namespace

auto main() -> int
{
   try {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      asio::io_context context;
      auto result = asio::co_spawn( context, request( info ? info : "" ), asio::use_future );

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
