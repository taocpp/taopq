// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

#include <QCoreApplication>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>

namespace pq = tao::pq;
using clock_type = std::chrono::steady_clock;
using namespace std::chrono_literals;

void check_deadline( const clock_type::time_point deadline )
{
   if( clock_type::now() >= deadline ) {
      throw std::runtime_error( "operation deadline expired" );
   }
}

auto query( std::string info, const clock_type::time_point deadline )
   -> pq::task< int >
{
   check_deadline( deadline );
   const auto connection = co_await pq::connection::connect_start( info );

   // Give the event loop a turn between the two operations.
   co_await pq::yield();
   check_deadline( deadline );
   const auto result = co_await connection->execute_start(
      "SELECT $1::integer + $2", 19, 23 );
   co_return result.as< int >();
}

class TaskRunner final
   : public QObject
{
   Q_OBJECT

public:
   TaskRunner( pq::task< int > operation,
               clock_type::time_point end,
               QObject* parent = nullptr )
      : QObject( parent ),
        task( std::move( operation ) ),
        deadline( end )
   {
      const auto ready = &QSocketNotifier::activated;
      connect( &reader, ready, this, &TaskRunner::advance );
      connect( &writer, ready, this, &TaskRunner::advance );
      timeout.setSingleShot( true );
      timeout.setTimerType( Qt::PreciseTimer );
      connect( &timeout, &QTimer::timeout, this, &TaskRunner::advance );

      // Let the caller connect both signals before the first poll.
      QTimer::singleShot( 0, this, &TaskRunner::advance );
   }

signals:
   void finished( int answer );
   void failed( const QString& message );

private:
   // Destroy both notifiers before an abandoned task closes its socket.
   std::optional< pq::task< int > > task;
   const clock_type::time_point deadline;
   QSocketNotifier reader{ QSocketNotifier::Read, this };
   QSocketNotifier writer{ QSocketNotifier::Write, this };
   QTimer timeout{ this };

   void waitFor( const pq::socket_interest interest )
   {
      // Check the socket and both directions after each pending poll.
      reader.setSocket( interest.socket );
      writer.setSocket( interest.socket );
      reader.setEnabled( interest.read );
      writer.setEnabled( interest.write );
      const auto left = std::chrono::ceil< std::chrono::milliseconds >(
         deadline - clock_type::now() );
      timeout.start( std::max( 0ms, left ) );
   }

   void advance()
   {
      // Disarm both watches before the task can replace or close the socket.
      reader.setEnabled( false );
      writer.setEnabled( false );
      timeout.stop();

      std::optional< int > answer;
      QString error;
      try {
         check_deadline( deadline );
         // Even a nested event loop must keep this runner alive during poll().
         const auto step = task->poll( pq::stop_on_yield );
         check_deadline( deadline );
         if( step.waiting() ) {
            waitFor( task->interest() );
            return;
         }
         if( step.yielded() ) {
            // Restarting timeout at 0ms can resume in the same dispatch.
            QTimer::singleShot( 0, this, &TaskRunner::advance );
            return;
         }
         answer = step.value();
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
         error = QStringLiteral( "Unknown task error" );
      }

      task.reset();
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
   try {
      QCoreApplication app( argc, argv );
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto deadline = clock_type::now() + 10s;
      TaskRunner op( query( info ? info : "", deadline ), deadline );

      QObject::connect( &op, &TaskRunner::finished, &app, []( int answer ) {
         if( answer != 42 ) {
            std::cerr << "Expected 42, got " << answer << '\n';
            QCoreApplication::exit( 1 );
            return;
         }
         std::cout << answer << '\n';
         QCoreApplication::quit();
      } );
      QObject::connect( &op, &TaskRunner::failed, &app, []( const QString& e ) {
         std::cerr << e.toStdString() << '\n';
         QCoreApplication::exit( 1 );
      } );
      return app.exec();
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return 1;
   }
}

#include "main.moc"
