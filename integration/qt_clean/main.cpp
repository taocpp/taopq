// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>

#include <tao/pq.hpp>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>

namespace pq = tao::pq;
using namespace std::chrono_literals;

class SumQuery final
   : public QObject
{
   Q_OBJECT

public:
   explicit SumQuery( QObject* parent = nullptr )
      : QObject( parent )
   {
      connect( &reader, &QSocketNotifier::activated, this, &SumQuery::advance );
      connect( &writer, &QSocketNotifier::activated, this, &SumQuery::advance );
      timeout.setSingleShot( true );
      timeout.setTimerType( Qt::PreciseTimer );
      connect( &timeout, &QTimer::timeout, this, &SumQuery::advance );
   }

   void start( const char* info, int a = 19, int b = 23 )
   {
      if( connecting || running ) {
         return;
      }

      left = a;
      right = b;
      constexpr auto limit = 10s;
      deadline = QDeadlineTimer( limit, Qt::PreciseTimer );
      timeout.start( limit );
      try {
         checkDeadline();
         connecting.emplace( pq::connection::connect_start( info ) );
      }
      catch( const std::exception& e ) {
         timeout.stop();
         emit failed( QString::fromUtf8( e.what() ) );
         return;
      }
      advance();
   }

signals:
   void finished( int answer );
   void failed( const QString& message );

private:
   int left = 0;
   int right = 0;
   QDeadlineTimer deadline;

   // Destroy both notifiers before an abandoned attempt closes its socket.
   std::optional< pq::connection_attempt > connecting;
   std::optional< pq::query_attempt > running;

   QSocketNotifier reader{ QSocketNotifier::Read, this };
   QSocketNotifier writer{ QSocketNotifier::Write, this };
   QTimer timeout{ this };

   void checkDeadline() const
   {
      if( deadline.hasExpired() ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   void waitFor( const pq::socket_interest interest )
   {
      // The socket itself can change while connecting.
      reader.setSocket( interest.socket );
      writer.setSocket( interest.socket );
      reader.setEnabled( interest.read );
      writer.setEnabled( interest.write );
   }

   bool connectDatabase()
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

   void advance()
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
      catch( const pq::sql_error& e ) {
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
};

auto main( int argc, char** argv ) -> int
{
   QCoreApplication app( argc, argv );
   SumQuery query;

   QObject::connect( &query, &SumQuery::finished, &app, []( int answer ) {
      if( answer != 42 ) {
         std::cerr << "Expected 42, got " << answer << '\n';
         QCoreApplication::exit( 1 );
         return;
      }
      std::cout << answer << '\n';
      QCoreApplication::quit();
   } );
   QObject::connect( &query, &SumQuery::failed, &app, []( const QString& e ) {
      std::cerr << e.toStdString() << '\n';
      QCoreApplication::exit( 1 );
   } );

   // Even an immediate connection failure needs a running event loop.
   QTimer::singleShot( 0, &query, [ &query ] {
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      query.start( info ? info : "" );
   } );
   return app.exec();
}

#include "main.moc"
