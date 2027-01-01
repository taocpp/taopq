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

request::request( tao::pq::task< int > task, const clock_type::time_point expiry, QObject* parent )
   : QObject( parent ),
     op( std::move( task ) ),
     deadline( expiry )
{
   connect( &reader, &QSocketNotifier::activated, this, &request::advance );
   connect( &writer, &QSocketNotifier::activated, this, &request::advance );
   timer.setSingleShot( true );
   timer.setTimerType( Qt::PreciseTimer );
   connect( &timer, &QTimer::timeout, this, &request::advance );

   // Let the caller connect both signals before the first poll.
   QTimer::singleShot( 0, this, &request::advance );
}

void request::advance()
{
   if( !op ) {
      return;
   }

   // Polling may close or replace the socket.
   reader.setEnabled( false );
   writer.setEnabled( false );
   std::optional< int > answer;
   QString message;
   try {
      check_deadline( deadline );
      const auto result = op->poll();
      check_deadline( deadline );
      if( !result ) {
         const auto interest = op->interest();
         reader.setSocket( interest.socket );
         writer.setSocket( interest.socket );
         reader.setEnabled( interest.read );
         writer.setEnabled( interest.write );
         const auto remaining = std::chrono::ceil< std::chrono::milliseconds >( deadline - clock_type::now() );
         timer.start( std::max( remaining, std::chrono::milliseconds::zero() ) );
         return;
      }
      answer = result;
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

   timer.stop();
   op.reset();
   if( answer ) {
      emit finished( *answer );
   }
   else {
      emit failed( message );
   }
}
