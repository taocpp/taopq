// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "batch.hpp"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

#include <boost/asio.hpp>

#include <tao/pq/experimental/boost_asio.hpp>

namespace
{
   namespace asio = boost::asio;
   using clock_type = std::chrono::steady_clock;

   void check_deadline( const clock_type::time_point deadline )
   {
      if( clock_type::now() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   auto start_copy( std::string info, const clock_type::time_point deadline )
      -> tao::pq::task< tao::pq::nonblocking_table_reader >
   {
      check_deadline( deadline );
      const auto c = co_await tao::pq::connection::connect_start( info );
      check_deadline( deadline );
      auto reader = tao::pq::table_reader::start(
         c->direct(), "COPY (SELECT generate_series(1, 1000)) TO STDOUT" );
      co_await reader.co_ready();
      // The reader keeps the connection alive across batches.
      co_return reader;
   }

   auto sum_rows( std::string info, const clock_type::time_point deadline )
      -> asio::awaitable< int >
   {
      auto reader = co_await start_copy( std::move( info ), deadline );
      int total = 0;
      // Asio posts the first poll of each new task to the executor.
      do {
         check_deadline( deadline );
      } while( co_await read_batch( reader, total ) );
      co_return total;
   }
}  // namespace

auto main() -> int
{
   try {
      using namespace std::chrono_literals;
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      asio::io_context context;
      const auto deadline = clock_type::now() + 10s;
      auto result = asio::co_spawn( context, sum_rows( info ? info : "", deadline ), asio::use_future );

      // This example owns the loop. On timeout, destroying it abandons COPY.
      context.run_until( deadline );
      if( result.wait_for( 0s ) != std::future_status::ready ) {
         throw std::runtime_error( "operation deadline expired" );
      }
      const auto total = result.get();
      check_deadline( deadline );
      std::cout << total << '\n';
      return ( total == 500500 ) ? EXIT_SUCCESS : EXIT_FAILURE;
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
