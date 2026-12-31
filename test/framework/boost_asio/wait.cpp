// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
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

   // A successful query may never time out or see a hangup. A socket pair
   // lets us control when the peer sends data, stays silent or closes.
   void run()
   {
      int sockets[ 2 ];
      TEST_ASSERT( socketpair( AF_UNIX, SOCK_STREAM, 0, sockets ) == 0 );
      const auto [ socket, peer ] = sockets;
      const tao::pq::socket_interest readable{ socket, true, false };
      const tao::pq::socket_interest writable{ socket, false, true };
      const tao::pq::socket_interest either{ socket, true, true };

      asio::io_context context;

      const auto wait = [ & ]( const tao::pq::socket_interest interest, const clock_type::time_point deadline ) {
         context.restart();
         auto result = asio::co_spawn( context, wait_for_socket( interest, deadline ), asio::use_future );
         context.run();
         TEST_ASSERT( fcntl( socket, F_GETFD ) != -1 );
         result.get();
      };

      // Only writing is possible. A combined wait must not require both events.
      wait( writable, clock_type::now() + 5s );
      wait( either, clock_type::now() + 5s );

      const auto deadline = clock_type::now() + 20ms;
      try {
         wait( readable, deadline );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "operation deadline expired" );
         TEST_ASSERT( clock_type::now() >= deadline );
      }

      // Leave the byte unread. Each new wait must see existing readiness.
      TEST_ASSERT( write( peer, "x", 1 ) == 1 );
      for( int i = 0; i < 3; ++i ) {
         wait( readable, clock_type::now() + 5s );
      }
      char byte;
      TEST_ASSERT( ( read( socket, &byte, 1 ) == 1 ) && ( byte == 'x' ) );

      TEST_ASSERT( close( peer ) == 0 );
      wait( readable, clock_type::now() + 5s );
      TEST_ASSERT( read( socket, &byte, 1 ) == 0 );
      TEST_ASSERT( close( socket ) == 0 );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
