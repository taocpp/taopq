// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "wait.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>

#include <glib.h>

#include <tao/pq.hpp>

namespace
{
   struct outcome
   {
      GMainLoop* loop;
      int answer = 0;
      std::exception_ptr error{};
   };

   struct request
   {
      outcome& result;
      socket_wait wait;
      tao::pq::connection_attempt connection;
      std::optional< tao::pq::query_attempt > query{};

      auto advance() noexcept -> gboolean
      {
         try {
            wait.resume();

            // Finish connecting and submit the statement once.
            if( !query ) {
               const auto c = connection.poll();
               if( !c ) {
                  return wait.watch( connection.interest() );
               }

               wait.check_deadline();
               query.emplace( c->execute_start( "SELECT $1::integer + $2", 19, 23 ) );
               wait.check_deadline();
            }

            // Poll immediately after submission, then resume on socket readiness.
            const auto response = query->poll();
            if( !response ) {
               return wait.watch( query->interest() );
            }
            result.answer = response->as< int >();
         }
         catch( ... ) {
            // Rethrow in C++ after the loop returns.
            result.error = std::current_exception();
         }

         g_main_loop_quit( result.loop );
         return G_SOURCE_REMOVE;
      }
   };

   void start_query( outcome& result, const char* info )
   {
      const auto deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
      auto* op = new request{ result, { deadline }, tao::pq::connection::connect_start( info ) };

      // The source owns the C++ state until completion or source destruction.
      auto* source = make_source(
         []( gpointer data ) noexcept { return static_cast< request* >( data )->advance(); },
         op,
         []( gpointer data ) noexcept { delete static_cast< request* >( data ); } );
      g_source_attach( source, g_main_loop_get_context( result.loop ) );
      g_source_unref( source );
   }
}  // namespace

auto main() -> int
{
   try {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const std::unique_ptr< GMainLoop, decltype( &g_main_loop_unref ) > loop( g_main_loop_new( nullptr, FALSE ), g_main_loop_unref );
      outcome result{ loop.get() };
      start_query( result, info ? info : "" );
      g_main_loop_run( loop.get() );

      if( result.error ) {
         std::rethrow_exception( result.error );
      }
      std::cout << result.answer << '\n';
      return ( result.answer == 42 ) ? EXIT_SUCCESS : EXIT_FAILURE;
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
