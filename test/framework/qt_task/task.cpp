// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "framework/task_queries.hpp"
#include "request.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <utility>

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

namespace
{
   using namespace std::chrono_literals;

   void check_tasks()
   {
      const auto info = tao::pq::internal::test_database();
      const auto c = tao::pq::connection::create( info );
      const auto other = tao::pq::connection::create( info );
      QEventLoop loop;
      QTimer::singleShot( 15'000, &loop, [] { TEST_FAILED; } );
      int completions = 0;
      request failure( divide( *c, 0 ), clock_type::now() + 5s );
      QObject::connect( &failure, &request::finished, &loop, [] { TEST_FAILED; } );
      QObject::connect( &failure, &request::failed, &loop, [ & ]( const QString& message ) {
         TEST_ASSERT( message.startsWith( "SQLSTATE 22012:" ) );
         TEST_ASSERT( c->is_idle() );
         ++completions;
         loop.quit();
      } );
      loop.exec();

      request success( sum( *c, *other ), clock_type::now() + 5s );
      QObject::connect( &success, &request::failed, &loop, [] { TEST_FAILED; } );
      QObject::connect( &success, &request::finished, &loop, [ & ]( const int answer ) {
         TEST_ASSERT( answer == 42 );
         ++completions;
         loop.quit();
      } );
      loop.exec();

      const auto blocker = other->transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17425, $1::integer)", c->backend_pid() );
      auto op = blocked( *c );
      TEST_ASSERT( !op.poll() );
      const auto deadline = clock_type::now() + 100ms;
      request timeout( std::move( op ), deadline );
      QObject::connect( &timeout, &request::finished, &loop, [] { TEST_FAILED; } );
      QObject::connect( &timeout, &request::failed, &loop, [ & ]( const QString& message ) {
         TEST_ASSERT( message == "operation deadline expired" );
         TEST_ASSERT( clock_type::now() >= deadline );
         TEST_ASSERT( !c->is_open() );
         ++completions;
         loop.quit();
      } );
      loop.exec();
      TEST_ASSERT( completions == 3 );

      // Destroy the parent after Qt has armed the pending task's notifiers.
      const auto pending = tao::pq::connection::create( info );
      blocker->execute( "SELECT pg_advisory_xact_lock(17425, $1::integer)", pending->backend_pid() );
      {
         QObject parent;
         auto* child = new request( blocked( *pending ), clock_type::now() + 5s, &parent );
         QObject::connect( child, &request::finished, &loop, [] { TEST_FAILED; } );
         QObject::connect( child, &request::failed, &loop, [] { TEST_FAILED; } );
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
