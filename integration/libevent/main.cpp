// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>

#include <event2/event.h>

#include <tao/pq.hpp>

namespace
{
   struct request
   {
      tao::pq::connection_attempt connection;
      std::optional< tao::pq::query_attempt > query{};

      // Destroy the watch before either attempt can close the borrowed socket.
      socket_wait wait;

      std::exception_ptr error{};
      int answer = 0;

      void watch( const tao::pq::socket_interest interest )
      {
         wait.watch(
            interest,
            []( evutil_socket_t, const short events, void* data ) noexcept { static_cast< request* >( data )->advance( events ); },
            this );
      }

      void advance( const short events = 0 ) noexcept
      {
         try {
            if( !wait.resume( events ) ) {
               return;
            }

            // Finish connecting and submit the statement once.
            if( !query ) {
               const auto c = connection.poll();
               if( !c ) {
                  return watch( connection.interest() );
               }

               wait.check_deadline();
               query.emplace( c->execute_start( "SELECT $1::integer + $2", 19, 23 ) );
               wait.check_deadline();
            }

            // Poll immediately after submission, then resume on socket readiness.
            const auto response = query->poll();
            if( !response ) {
               return watch( query->interest() );
            }
            answer = response->as< int >();
         }
         catch( ... ) {
            // Rethrow in C++ after the loop returns.
            error = std::current_exception();
         }
      }
   };

   auto run( const char* info ) -> int
   {
      using namespace std::chrono_literals;

      const std::unique_ptr< event_base, decltype( &event_base_free ) > base( event_base_new(), event_base_free );
      if( !base ) {
         throw std::runtime_error( "event_base_new() failed" );
      }

      const auto deadline = clock_type::now() + 10s;
      request op{
         .connection = tao::pq::connection::connect_start( info ),
         .wait = { base.get(), deadline }
      };
      op.advance();

      // The private loop returns when no callback schedules another wait.
      if( event_base_dispatch( base.get() ) < 0 ) {
         throw std::runtime_error( "event_base_dispatch() failed" );
      }
      if( op.error ) {
         std::rethrow_exception( op.error );
      }
      return op.answer;
   }
}  // namespace

auto main() -> int
{
   try {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto answer = run( info ? info : "" );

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
