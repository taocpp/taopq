// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "query.hpp"

#include <cstdlib>
#include <iostream>

#include <QCoreApplication>
#include <QTimer>

auto main( int argc, char* argv[] ) -> int
{
   QCoreApplication app( argc, argv );
   Query query;

   QObject::connect( &query, &Query::finished, &app, []( const int answer ) {
      std::cout << answer << '\n';
      QCoreApplication::exit( ( answer == 42 ) ? EXIT_SUCCESS : EXIT_FAILURE );
   } );
   QObject::connect( &query, &Query::failed, &app, []( const QString& message ) {
      std::cerr << message.toStdString() << '\n';
      QCoreApplication::exit( EXIT_FAILURE );
   } );

   // Start inside the event loop so even immediate failures can exit it.
   QTimer::singleShot( 0, &query, [ &query ] {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      query.start( info ? info : "" );
   } );
   return app.exec();
}
