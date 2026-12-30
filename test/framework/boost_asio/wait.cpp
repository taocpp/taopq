// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <stdexcept>
#include <string_view>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
   using namespace std::chrono_literals;

   void run()
   {
      int sockets[ 2 ];
      TEST_ASSERT( socketpair( AF_UNIX, SOCK_STREAM, 0, sockets ) == 0 );
      const auto [ socket, peer ] = sockets;
      asio::io_context context;

      const auto wait = [ & ]( const bool read, const bool write, const clock_type::time_point deadline ) {
         context.restart();
         auto result = asio::co_spawn( context, wait_for_socket( { socket, read, write }, deadline ), asio::use_future );
         context.run();
         TEST_ASSERT( fcntl( socket, F_GETFD ) != -1 );
         result.get();
      };

      // Only writing is possible. A combined wait must not require both events.
      wait( false, true, clock_type::now() + 5s );
      wait( true, true, clock_type::now() + 5s );

      const auto deadline = clock_type::now() + 20ms;
      try {
         wait( true, false, deadline );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "query deadline expired" );
         TEST_ASSERT( clock_type::now() >= deadline );
      }

      // Leave the byte unread. Each new wait must see existing readiness.
      TEST_ASSERT( write( peer, "x", 1 ) == 1 );
      for( int i = 0; i < 3; ++i ) {
         wait( true, false, clock_type::now() + 5s );
      }
      char byte;
      TEST_ASSERT( ( read( socket, &byte, 1 ) == 1 ) && ( byte == 'x' ) );

      TEST_ASSERT( close( peer ) == 0 );
      wait( true, false, clock_type::now() + 5s );
      TEST_ASSERT( read( socket, &byte, 1 ) == 0 );
      TEST_ASSERT( close( socket ) == 0 );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
