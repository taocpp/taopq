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
      throw std::runtime_error( "PostgreSQL operation timed out" );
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
   TaskRunner( pq::task< int > operation, clock_type::time_point end )
      : task( std::move( operation ) ),
        deadline( end )
   {
      const auto ready = &QSocketNotifier::activated;
      connect( &reader, ready, this, &TaskRunner::advance );
      connect( &writer, ready, this, &TaskRunner::advance );
      timeout.setSingleShot( true );
      timeout.setTimerType( Qt::PreciseTimer );
      connect( &timeout, &QTimer::timeout, this, &TaskRunner::advance );
      QTimer::singleShot( 0, this, &TaskRunner::advance );
   }

signals:
   void finished( int answer );
   void failed( const QString& message );

private:
   std::optional< pq::task< int > > task;
   const clock_type::time_point deadline;
   QSocketNotifier reader{ QSocketNotifier::Read };
   QSocketNotifier writer{ QSocketNotifier::Write };
   QTimer timeout;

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
         const auto step = task->poll( pq::stop_on_yield );
         check_deadline( deadline );
         if( step.waiting() ) {
            waitFor( task->interest() );
            return;
         }
         if( step.yielded() ) {
            // A yield has no socket interest. Resume on a later turn.
            QTimer::singleShot( 0, this, &TaskRunner::advance );
            return;
         }
         answer = step.value();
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
   QCoreApplication app( argc, argv );
   const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
   const auto deadline = clock_type::now() + 10s;
   TaskRunner task( query( info ? info : "", deadline ), deadline );
   QObject::connect( &task, &TaskRunner::finished, &app, []( int answer ) {
      if( answer != 42 ) {
         std::cerr << "Expected 42, got " << answer << '\n';
         QCoreApplication::exit( 1 );
         return;
      }
      std::cout << answer << '\n';
      QCoreApplication::quit();
   } );
   QObject::connect( &task, &TaskRunner::failed, &app, []( const QString& e ) {
      std::cerr << e.toStdString() << '\n';
      QCoreApplication::exit( 1 );
   } );
   return app.exec();
}

#include "main.moc"
