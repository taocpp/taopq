// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "query.hpp"

#include <chrono>
#include <exception>
#include <optional>
#include <stdexcept>

#include <tao/pq.hpp>

SumQuery::SumQuery( QObject* parent )
   : QObject( parent )
{
   connect( &reader, &QSocketNotifier::activated, this, &SumQuery::advance );
   connect( &writer, &QSocketNotifier::activated, this, &SumQuery::advance );
   timeout.setSingleShot( true );
   timeout.setTimerType( Qt::PreciseTimer );
   connect( &timeout, &QTimer::timeout, this, &SumQuery::advance );
}

void SumQuery::start( const char* info, const int a, const int b )
{
   if( connecting || running ) {
      return;
   }

   left = a;
   right = b;

   using namespace std::chrono_literals;
   constexpr auto limit = 10s;
   deadline = QDeadlineTimer( limit, Qt::PreciseTimer );
   timeout.start( limit );
   try {
      checkDeadline();
      connecting.emplace( tao::pq::connection::connect_start( info ) );
   }
   catch( const std::exception& e ) {
      timeout.stop();
      emit failed( QString::fromUtf8( e.what() ) );
      return;
   }
   advance();
}

bool SumQuery::connectDatabase()
{
   const auto connection = connecting->poll();
   if( !connection ) {
      waitFor( connecting->interest() );
      return false;
   }

   connecting.reset();
   checkDeadline();
   // The query attempt keeps the connection alive.
   running.emplace( connection->execute_start(
      "SELECT $1::integer + $2", left, right ) );
   checkDeadline();
   return true;
}

void SumQuery::advance()
{
   // Either event suffices. Polling can invalidate the socket.
   reader.setEnabled( false );
   writer.setEnabled( false );

   std::optional< int > answer;
   QString error;
   try {
      checkDeadline();
      if( connecting && !connectDatabase() ) {
         return;
      }

      const auto result = running->poll();
      if( !result ) {
         waitFor( running->interest() );
         return;
      }
      checkDeadline();
      answer = result->as< int >();
   }
   catch( const tao::pq::sql_error& e ) {
      error = QStringLiteral( "SQLSTATE %1: %2" )
                 .arg( QString::fromStdString( e.sqlstate ),
                       QString::fromUtf8( e.what() ) );
   }
   catch( const std::exception& e ) {
      error = QString::fromUtf8( e.what() );
   }
   catch( ... ) {
      error = QStringLiteral( "Unknown PostgreSQL error" );
   }

   // A directly connected slot can start the next operation.
   timeout.stop();
   running.reset();
   connecting.reset();
   if( answer ) {
      emit finished( *answer );
   }
   else {
      emit failed( error );
   }
}

void SumQuery::waitFor( const tao::pq::socket_interest interest )
{
   // The socket itself can change while connecting.
   reader.setSocket( interest.socket );
   writer.setSocket( interest.socket );
   reader.setEnabled( interest.read );
   writer.setEnabled( interest.write );
}

void SumQuery::checkDeadline() const
{
   // A ready socket can run before Qt delivers the timer signal.
   if( deadline.hasExpired() ) {
      throw std::runtime_error( "operation deadline expired" );
   }
}
