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

Request::Request( tao::pq::task< int > operation, const clock_type::time_point expiry, QObject* parent )
   : QObject( parent ),
     task( std::move( operation ) ),
     deadline( expiry )
{
   connect( &readNotifier, &QSocketNotifier::activated, this, &Request::advance );
   connect( &writeNotifier, &QSocketNotifier::activated, this, &Request::advance );
   timer.setSingleShot( true );
   timer.setTimerType( Qt::PreciseTimer );
   connect( &timer, &QTimer::timeout, this, &Request::advance );

   // Let the caller connect both signals before the first poll.
   QTimer::singleShot( 0, this, &Request::advance );
}

void Request::advance()
{
   if( !task ) {
      return;
   }

   // Stop all callbacks before a poll can enter a nested event loop or change the socket.
   timer.stop();
   readNotifier.setEnabled( false );
   writeNotifier.setEnabled( false );

   std::optional< int > answer;
   QString message;
   try {
      const auto step = pollTask();
      if( step.yielded() ) {
         // Queue one more turn only while this request is alive.
         QTimer::singleShot( 0, this, &Request::advance );
         return;
      }
      if( step.waiting() ) {
         waitForSocket();
         return;
      }
      answer = step.value();
   }
   catch( const tao::pq::sql_error& e ) {
      message = QStringLiteral( "SQLSTATE %1: " ).arg( QString::fromStdString( e.sqlstate ) ) + QString::fromUtf8( e.what() );
   }
   catch( const std::exception& e ) {
      message = QString::fromUtf8( e.what() );
   }
   catch( ... ) {
      message = QStringLiteral( "Unknown task failure" );
   }

   // A connected slot can run immediately, so release the task before signaling.
   task.reset();
   if( answer ) {
      emit finished( *answer );
   }
   else {
      emit failed( message );
   }
}

auto Request::pollTask() -> tao::pq::task_step< int >
{
   // Socket readiness can beat the timer, and a poll can run past the deadline.
   check_deadline( deadline );
   const auto result = task->poll( tao::pq::stop_on_yield );
   check_deadline( deadline );
   return result;
}

void Request::waitForSocket()
{
   // Each I/O wait can request a different socket or direction.
   const auto interest = task->interest();
   readNotifier.setSocket( interest.socket );
   writeNotifier.setSocket( interest.socket );
   readNotifier.setEnabled( interest.read );
   writeNotifier.setEnabled( interest.write );

   // Keep the original deadline across all waits, rounding up to Qt's milliseconds.
   using namespace std::chrono;
   const auto remaining = ceil< milliseconds >( deadline - clock_type::now() );
   timer.start( std::max( remaining, milliseconds::zero() ) );
}
