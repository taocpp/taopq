// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <string>
#include <utility>

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

namespace
{
   using namespace std::chrono_literals;

   void run_and_process_pending_events( QEventLoop& loop )
   {
      loop.exec();
      // Destroying the runner would cancel queued callbacks and hide a second signal.
      QCoreApplication::processEvents();
   }

   auto connect_and_yield( std::string info ) -> tao::pq::task< int >
   {
      const auto c = co_await tao::pq::connection::connect_start( info );
      co_await tao::pq::yield();
      const auto r = co_await c->execute_start( "SELECT $1::integer + $2", 19, 23 );
      co_return r.as< int >();
   }

   void check_answer( tao::pq::task< int > operation, QEventLoop& loop )
   {
      int completions = 0;
      TaskRunner request( std::move( operation ), clock_type::now() + 5s );
      QObject::connect( &request, &TaskRunner::failed, &loop, [] { TEST_FAILED; } );
      QObject::connect( &request, &TaskRunner::finished, &loop, [ & ]( const int answer ) {
         TEST_ASSERT( answer == 42 );
         ++completions;
         loop.quit();
      } );
      run_and_process_pending_events( loop );
      TEST_ASSERT( completions == 1 );
   }

   void check_sql_error( tao::pq::connection& c, QEventLoop& loop )
   {
      int failures = 0;
      TaskRunner request( after_yield( divide( c, 0 ) ), clock_type::now() + 5s );
      QObject::connect( &request, &TaskRunner::finished, &loop, [] { TEST_FAILED; } );
      QObject::connect( &request, &TaskRunner::failed, &loop, [ & ]( const QString& message ) {
         TEST_ASSERT( message.startsWith( "SQLSTATE 22012:" ) );
         TEST_ASSERT( c.is_idle() );
         ++failures;
         loop.quit();
      } );
      run_and_process_pending_events( loop );
      TEST_ASSERT( failures == 1 );
   }

   void check_yields( tao::pq::connection& c, tao::pq::connection& other, QEventLoop& loop )
   {
      int phase = 0;
      int completions = 0;
      TaskRunner request( yielding_query( c, phase ), clock_type::now() + 5s );
      QObject::connect( &request, &TaskRunner::failed, &loop, [] { TEST_FAILED; } );
      QObject::connect( &request, &TaskRunner::finished, &loop, [ & ]( const int answer ) {
         TEST_ASSERT( answer == 42 );
         ++completions;
      } );
      QCoreApplication::processEvents();
      check_turns( phase, c, other, [] { QCoreApplication::processEvents(); } );
      TEST_ASSERT( completions == 1 );

      // Destroy the receiver while the continuation is queued.
      phase = 0;
      {
         QObject parent;
         auto* child = new TaskRunner( yielding_query( c, phase ), clock_type::now() + 5s, &parent );
         QObject::connect( child, &TaskRunner::finished, &loop, [] { TEST_FAILED; } );
         QObject::connect( child, &TaskRunner::failed, &loop, [] { TEST_FAILED; } );
         QCoreApplication::processEvents();
         TEST_ASSERT( phase == 1 );
      }
      QCoreApplication::processEvents();
      TEST_ASSERT( phase == 1 );
      TEST_ASSERT( completions == 1 );
   }

   auto nested_loop( tao::pq::connection& c, bool& nested_loop_exited ) -> tao::pq::task< int >
   {
      const auto answer = co_await blocked( c );
      // Simulate a modal dialog that processes events past the request deadline.
      QEventLoop nested;
      QTimer::singleShot( 1'100, Qt::PreciseTimer, &nested, &QEventLoop::quit );
      nested.exec();
      nested_loop_exited = true;
      co_return answer;
   }

   void check_nested_timeout( tao::pq::connection& c, tao::pq::connection& other, QEventLoop& loop )
   {
      const auto blocker = hold_query( c, other );
      bool nested_loop_exited = false;
      int failures = 0;
      const auto deadline = clock_type::now() + 1s;
      TaskRunner request( nested_loop( c, nested_loop_exited ), deadline );
      QObject::connect( &request, &TaskRunner::finished, &loop, [] { TEST_FAILED; } );
      QObject::connect( &request, &TaskRunner::failed, &loop, [ & ]( const QString& message ) {
         TEST_ASSERT( nested_loop_exited );
         TEST_ASSERT( message == "operation deadline expired" );
         TEST_ASSERT( clock_type::now() >= deadline );
         ++failures;
         loop.quit();
      } );

      // Arm the socket notifier and deadline timer before releasing the query.
      QCoreApplication::processEvents();
      TEST_ASSERT( !c.is_idle() );
      blocker->rollback();
      run_and_process_pending_events( loop );
      TEST_ASSERT( failures == 1 );
      TEST_ASSERT( c.is_idle() && ( c.execute( "SELECT 42" ).as< int >() == 42 ) );
   }

   void check_timeout( tao::pq::connection& c, tao::pq::connection& other, QEventLoop& loop )
   {
      const auto blocker = hold_query( c, other );
      auto op = blocked( c );
      TEST_ASSERT( !op.poll() );
      int failures = 0;
      const auto deadline = clock_type::now() + 100ms;
      TaskRunner request( after_yield( std::move( op ) ), deadline );
      QObject::connect( &request, &TaskRunner::finished, &loop, [] { TEST_FAILED; } );
      QObject::connect( &request, &TaskRunner::failed, &loop, [ & ]( const QString& message ) {
         TEST_ASSERT( message == "operation deadline expired" );
         TEST_ASSERT( clock_type::now() >= deadline );
         TEST_ASSERT( !c.is_open() );
         ++failures;
         loop.quit();
      } );
      run_and_process_pending_events( loop );
      TEST_ASSERT( failures == 1 );
      blocker->rollback();
   }

   void check_tasks()
   {
      const auto info = tao::pq::internal::test_database();
      const auto c = tao::pq::connection::create( info );
      const auto other = tao::pq::connection::create( info );
      QEventLoop loop;
      QTimer::singleShot( 15'000, &loop, [] { TEST_FAILED; } );
      check_yields( *c, *other, loop );
      // Keep the newly connected session alive across a queued continuation.
      check_answer( connect_and_yield( info ), loop );
      check_sql_error( *c, loop );
      check_answer( sum( *c, *other ), loop );
      check_nested_timeout( *c, *other, loop );
      check_timeout( *c, *other, loop );

      // Destroy the parent after Qt has armed the pending task's notifiers.
      const auto pending = tao::pq::connection::create( info );
      const auto blocker = hold_query( *pending, *other );
      {
         QObject parent;
         auto* child = new TaskRunner( blocked( *pending ), clock_type::now() + 5s, &parent );
         QObject::connect( child, &TaskRunner::finished, &loop, [] { TEST_FAILED; } );
         QObject::connect( child, &TaskRunner::failed, &loop, [] { TEST_FAILED; } );
         QCoreApplication::processEvents();
         TEST_ASSERT( pending->is_open() && !pending->is_idle() );
      }
      TEST_ASSERT( !pending->is_open() );
      blocker->rollback();
   }
}  // namespace

auto main( int argc, char* argv[] ) -> int
{
   QCoreApplication app( argc, argv );
   return tao::pq::internal::run_test( check_tasks );
}
