// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

#include <QCoreApplication>

#include <tao/pq.hpp>
#include <tao/pq/experimental/qt.hpp>

namespace
{
   using clock_type = std::chrono::steady_clock;

   void check_deadline( const clock_type::time_point deadline )
   {
      if( clock_type::now() >= deadline ) {
         throw tao::pq::timeout_reached( "operation deadline expired" );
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
}  // namespace

auto main( int argc, char* argv[] ) -> int
{
   try {
      using namespace std::chrono_literals;
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto deadline = clock_type::now() + 10s;
      std::exception_ptr error;
      int answer = 0;

      QCoreApplication app( argc, argv );
      tao::pq::qt::task_group tasks( &app );
      auto db = tao::pq::with_error_handler( tasks, [ & ]( std::exception_ptr e ) {
         error = e;
         QCoreApplication::quit();
      } );
      db.submit( query( info ? info : "", deadline ), deadline, [ & ]( int value ) {
         answer = value;
         QCoreApplication::quit();
      } );
      app.exec();

      if( error ) {
         std::rethrow_exception( error );
      }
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
