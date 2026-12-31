// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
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
   if( isRunning() ) {
      return;
   }

   constexpr int timeout = 10'000;
   deadline = QDeadlineTimer( timeout, Qt::PreciseTimer );
   timer.start( timeout );
   try {
      attempt.emplace( tao::pq::connection::connect_start( info ) );
   }
   catch( const std::exception& e ) {
      fail( e );
      return;
   }
   advance();
}

bool Query::isRunning() const noexcept
{
   return attempt.has_value() || query.has_value();
}

void Query::advance()
{
   if( !isRunning() ) {
      return;
   }

   // Either notifier can resume us. Polling may change the socket.
   stopWatching();
   std::optional< int > answer;
   try {
      checkDeadline();
      if( !query && !connectDatabase() ) {
         return;
      }

      answer = readResult();
   }
   catch( const std::exception& e ) {
      fail( e );
      return;
   }

   if( answer ) {
      // A connected slot can start another query immediately.
      reset();
      emit finished( *answer );
   }
}

bool Query::connectDatabase()
{
   const auto connection = attempt->poll();
   if( !connection ) {
      waitForSocket( attempt->interest() );
      return false;
   }

   attempt.reset();
   checkDeadline();
   query.emplace( connection->execute_start( "SELECT $1::integer + $2", 19, 23 ) );
   return true;
}

auto Query::readResult() -> std::optional< int >
{
   checkDeadline();
   if( auto result = query->poll() ) {
      return result->as< int >();
   }

   waitForSocket( query->interest() );
   return std::nullopt;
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

void Query::fail( const std::exception& e )
{
   reset();
   auto message = QString::fromUtf8( e.what() );
   if( const auto* sql = dynamic_cast< const tao::pq::sql_error* >( &e ) ) {
      message.prepend( QStringLiteral( "SQLSTATE %1: " ).arg( QString::fromStdString( sql->sqlstate ) ) );
   }
   emit failed( message );
}

void Query::reset()
{
   stopWatching();
   timer.stop();
   query.reset();
   attempt.reset();
}

void Query::checkDeadline() const
{
   // A ready socket can run before Qt delivers the timer signal.
   if( !timer.isActive() || deadline.hasExpired() ) {
      throw std::runtime_error( "operation deadline expired" );
   }
}
