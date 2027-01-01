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
   SumQuery query;

   QObject::connect( &query, &SumQuery::finished, &app, []( int answer ) {
      if( answer != 42 ) {
         std::cerr << "Expected 42, got " << answer << '\n';
         QCoreApplication::exit( EXIT_FAILURE );
         return;
      }
      std::cout << answer << '\n';
      QCoreApplication::quit();
   } );
   QObject::connect( &query, &SumQuery::failed, &app, []( const QString& e ) {
      std::cerr << e.toStdString() << '\n';
      QCoreApplication::exit( EXIT_FAILURE );
   } );

   // Even an immediate connection failure needs a running event loop.
   QTimer::singleShot( 0, &query, [ &query ] {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      query.start( info ? info : "", 19, 23 );
   } );
   return app.exec();
}
