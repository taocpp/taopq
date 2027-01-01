// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "query.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <QCoreApplication>
#include <QTimer>

namespace
{
   // The example quits after one query. Reuse the same SumQuery from both
   // completion slots to check that it resets before emitting either signal.
   void run()
   {
      const auto info = tao::pq::internal::test_database();
      SumQuery query;
      int successes = 0;
      bool saw_failure = false;

      // Complete twice, fail with invalid settings, then recover with a final success.
      const auto finished = [ & ]( const int answer ) {
         ++successes;
         switch( successes ) {
            case 1:
               TEST_ASSERT( answer == 42 );
               query.start( info.c_str(), 17, -17 );
               break;
            case 2:
               TEST_ASSERT( answer == 0 );
               query.start( "invalid_reuse_option=1", 1, 2 );
               break;
            case 3:
               TEST_ASSERT( saw_failure );
               TEST_ASSERT( answer == -1 );
               QCoreApplication::quit();
               break;
            default:
               TEST_FAILED;
         }
      };

      const auto failed = [ & ]( const QString& message ) {
         TEST_ASSERT( ( successes == 2 ) && !saw_failure );
         TEST_ASSERT( message.contains( "invalid_reuse_option" ) );
         saw_failure = true;
         query.start( info.c_str(), 5, -6 );
      };

      // Restart before the signal returns. A queued connection would hide
      // cleanup that incorrectly runs after the signal.
      QObject::connect( &query, &SumQuery::finished, &query, finished, Qt::DirectConnection );
      QObject::connect( &query, &SumQuery::failed, &query, failed, Qt::DirectConnection );

      // A missed restart leaves no live query timer to wake the loop.
      QTimer::singleShot( 35'000, &query, [] { TEST_FAILED; } );
      QTimer::singleShot( 0, &query, [ & ] {
         query.start( info.c_str(), 19, 23 );
         // An active query must ignore another start, even with invalid settings.
         query.start( "unexpected_second_start=1", 0, 0 );
      } );

      TEST_ASSERT( QCoreApplication::exec() == 0 );
      TEST_ASSERT( ( successes == 3 ) && saw_failure );
   }
}  // namespace

auto main( int argc, char* argv[] ) -> int
{
   QCoreApplication app( argc, argv );
   return tao::pq::internal::run_test( run );
}
