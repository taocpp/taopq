// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../attempt.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

#include <libpq-fe.h>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto* info = connection_string ? connection_string : "";

      bool ready = false;
      const auto listener = tao::pq::connection::create( info );
      const auto sender = tao::pq::connection::create( info );

      const auto pid = listener->backend_pid();
      const auto channel = "report_" + std::to_string( pid );

      listener->set_notification_handler(
         channel,
         [ &ready ]( const tao::pq::notification& n ) {
            const std::string_view payload = n.payload();
            if( payload == "ready" ) {
               ready = true;
            }
         } );

      listener->listen( channel );
      sender->notify( channel, "ready" );

      const auto deadline = PQgetCurrentTimeUSec() + 5'000'000;

      // Dispatch messages already buffered by libpq before waiting.
      listener->dispatch_notifications();
      while( !ready ) {
         wait_for_socket(
            { listener->socket(), true, false }, deadline );
         listener->read_and_dispatch_notifications();
      }

      std::cout << "Report ready\n";
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
