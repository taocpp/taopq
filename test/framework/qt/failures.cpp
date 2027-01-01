// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "query.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>

#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

namespace
{
   using namespace std::chrono_literals;

   void check_sql_error_recovery()
   {
      const auto info = tao::pq::internal::test_database();
      QEventLoop loop;
      SumQuery query;
      bool saw_error = false;
      int successes = 0;
      const auto failed = [ & ]( const QString& message ) {
         TEST_ASSERT( !saw_error );
         TEST_ASSERT( message.startsWith( "SQLSTATE 22003:" ) );
         saw_error = true;
         // The failed query must be released before this slot runs.
         query.start( info.c_str(), 19, 23 );
      };
      QObject::connect( &query, &SumQuery::failed, &loop, failed, Qt::DirectConnection );
      QObject::connect( &query, &SumQuery::finished, &loop, [ & ]( const int answer ) {
         TEST_ASSERT( saw_error );
         TEST_ASSERT( answer == 42 );
         ++successes;
         loop.quit();
      } );

      QTimer::singleShot( 25s, &loop, [] { TEST_FAILED; } );
      // Both parameters fit PostgreSQL integer, but their sum does not.
      query.start( info.c_str(), 2'147'483'647, 1 );
      loop.exec();
      TEST_ASSERT( successes == 1 );
   }

   enum class scenario
   {
      expiry,
      destruction
   };

   void check_pending( const scenario test )
   {
      // Accept libpq's startup packet but never reply. Only the deadline
      // or destruction of the query should close the client socket.
      QTcpServer server;
      TEST_ASSERT( server.listen( QHostAddress::LocalHost ) );
      const auto info = "host=127.0.0.1 hostaddr=127.0.0.1 sslmode=disable gssencmode=disable port=" + std::to_string( server.serverPort() );
      QEventLoop loop;
      auto parent = std::make_unique< QObject >();
      auto* query = new SumQuery( parent.get() );
      bool waiting = false;
      int failures = 0;
      const auto earliest = std::chrono::steady_clock::now() + 10s;
      QObject::connect( query, &SumQuery::finished, &loop, [] { TEST_FAILED; } );
      QObject::connect( query, &SumQuery::failed, &loop, [ & ]( const QString& message ) {
         TEST_ASSERT( waiting && ( test == scenario::expiry ) );
         TEST_ASSERT( message == "operation deadline expired" );
         TEST_ASSERT( std::chrono::steady_clock::now() >= earliest );
         ++failures;
      } );
      QObject::connect( &server, &QTcpServer::newConnection, &loop, [ & ] {
         auto* peer = server.nextPendingConnection();
         TEST_ASSERT( peer );
         QObject::connect( peer, &QTcpSocket::readyRead, &loop, [ & ] {
            if( waiting ) {
               return;
            }
            const auto readers = query->findChildren< QSocketNotifier* >();
            TEST_ASSERT( std::ranges::any_of( readers, []( const QSocketNotifier* notifier ) {
               return notifier->isEnabled() && ( notifier->type() == QSocketNotifier::Read );
            } ) );
            waiting = true;
            if( test == scenario::destruction ) {
               parent.reset();
            }
         } );
         QObject::connect( peer, &QTcpSocket::disconnected, &loop, &QEventLoop::quit );
      } );

      QTimer::singleShot( 15s, &loop, [] { TEST_FAILED; } );
      query->start( info.c_str(), 19, 23 );
      loop.exec();
      TEST_ASSERT( waiting );
      const int expected = ( test == scenario::expiry ) ? 1 : 0;
      TEST_ASSERT( failures == expected );
   }

   void run()
   {
      check_sql_error_recovery();
      check_pending( scenario::destruction );
      check_pending( scenario::expiry );
   }
}  // namespace

auto main( int argc, char* argv[] ) -> int
{
   QCoreApplication app( argc, argv );
   return tao::pq::internal::run_test( run );
}
