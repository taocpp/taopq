// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "query.hpp"

#include <exception>
#include <stdexcept>

#include <tao/pq.hpp>

Query::Query( QObject* parent )
   : QObject( parent )
{
   connect( &readNotifier, &QSocketNotifier::activated, this, &Query::advance );
   connect( &writeNotifier, &QSocketNotifier::activated, this, &Query::advance );

   timer.setSingleShot( true );
   timer.setTimerType( Qt::PreciseTimer );
   connect( &timer, &QTimer::timeout, this, &Query::advance );
}

void Query::start( const char* info )
{
   if( attempt ) {
      return;
   }

   constexpr int timeout = 10'000;
   deadline = QDeadlineTimer( timeout, Qt::PreciseTimer );
   timer.start( timeout );
   try {
      attempt.emplace( tao::pq::connection::connect_start( info ) );
   }
   catch( const std::exception& e ) {
      finish();
      emit failed( QString::fromUtf8( e.what() ) );
      return;
   }
   advance();
}

void Query::advance()
{
   if( !attempt ) {
      return;
   }

   // Either notifier can resume us. Polling may change the socket.
   stopWatching();
   int answer;
   try {
      checkDeadline();
      if( transaction ) {
         // libpq can check for input even on write readiness.
         transaction->connection()->consume_input();
      }
      else if( !connectDatabase() ) {
         return;
      }

      checkDeadline();
      auto& connection = *transaction->connection();
      const bool write = !connection.try_flush();

      // Check for a buffered result before waiting for another signal.
      auto result = transaction->try_get_result();
      if( !result ) {
         waitForSocket( { connection.socket(), true, write } );
         return;
      }
      answer = result->as< int >();
   }
   catch( const std::exception& e ) {
      finish();
      emit failed( QString::fromUtf8( e.what() ) );
      return;
   }

   // A connected slot can run immediately. Release resources before emitting.
   finish();
   emit finished( answer );
}

bool Query::connectDatabase()
{
   const auto connection = attempt->poll();
   if( !connection ) {
      waitForSocket( attempt->interest() );
      return false;
   }

   checkDeadline();
   transaction = connection->direct();
   transaction->send( "SELECT $1::integer + $2", 19, 23 );
   return true;
}

void Query::waitForSocket( const tao::pq::socket_interest interest )
{
   readNotifier.setSocket( interest.socket );
   writeNotifier.setSocket( interest.socket );
   readNotifier.setEnabled( interest.read );
   writeNotifier.setEnabled( interest.write );
}

void Query::stopWatching()
{
   readNotifier.setEnabled( false );
   writeNotifier.setEnabled( false );
}

void Query::finish()
{
   stopWatching();
   timer.stop();
   transaction.reset();
   attempt.reset();
}

void Query::checkDeadline() const
{
   // A ready socket can run before Qt delivers the timer signal.
   if( !timer.isActive() || deadline.hasExpired() ) {
      throw std::runtime_error( "query deadline expired" );
   }
}
