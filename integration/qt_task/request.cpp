// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "request.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <optional>
#include <stdexcept>
#include <utility>

#include <tao/pq/exception.hpp>

void check_deadline( const clock_type::time_point deadline )
{
   if( clock_type::now() >= deadline ) {
      throw std::runtime_error( "operation deadline expired" );
   }
}

TaskRunner::TaskRunner( tao::pq::task< int > operation,
                        const clock_type::time_point end,
                        QObject* parent )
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

void TaskRunner::advance()
{
   // Stop all callbacks before a poll can enter a nested event loop
   // or change the socket.
   reader.setEnabled( false );
   writer.setEnabled( false );
   timeout.stop();

   std::optional< int > answer;
   QString error;
   try {
      // Socket readiness can beat the timer, and a poll can run past
      // the deadline. Keep the runner alive throughout the poll.
      check_deadline( deadline );
      const auto step = task->poll( tao::pq::stop_on_yield );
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
   catch( const tao::pq::sql_error& e ) {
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

   // A connected slot can run immediately, so release the task first.
   task.reset();
   if( answer ) {
      emit finished( *answer );
   }
   else {
      emit failed( error );
   }
}

void TaskRunner::waitFor( const tao::pq::socket_interest interest )
{
   // Check the socket and both directions after each pending poll.
   reader.setSocket( interest.socket );
   writer.setSocket( interest.socket );
   reader.setEnabled( interest.read );
   writer.setEnabled( interest.write );

   // Keep the original deadline across waits. Round up to milliseconds.
   using namespace std::chrono_literals;
   const auto remaining = std::chrono::ceil< std::chrono::milliseconds >(
      deadline - clock_type::now() );
   timeout.start( std::max( 0ms, remaining ) );
}
