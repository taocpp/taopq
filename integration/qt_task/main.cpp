// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "request.hpp"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

#include <QCoreApplication>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

namespace
{
   // One poll can finish connecting and submit the query before the timer runs.
   auto query( std::string info, const clock_type::time_point deadline ) -> tao::pq::task< int >
   {
      check_deadline( deadline );
      const auto c = co_await tao::pq::connection::connect_start( info );
      check_deadline( deadline );
      const auto r = co_await c->execute_start( "SELECT $1::integer + $2", 19, 23 );
      co_return r.as< int >();
   }
}  // namespace

auto main( int argc, char* argv[] ) -> int
{
   try {
      using namespace std::chrono_literals;
      QCoreApplication app( argc, argv );
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto deadline = clock_type::now() + 10s;

      // Request owns the task. Keep it alive until a completion signal exits the loop.
      Request request( query( info ? info : "", deadline ), deadline );

      QObject::connect( &request, &Request::finished, &app, []( const int answer ) {
         std::cout << answer << '\n';
         QCoreApplication::exit( ( answer == 42 ) ? EXIT_SUCCESS : EXIT_FAILURE );
      } );
      QObject::connect( &request, &Request::failed, &app, []( const QString& message ) {
         std::cerr << message.toStdString() << '\n';
         QCoreApplication::exit( EXIT_FAILURE );
      } );
      return app.exec();
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
