// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/multiplexed_query.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace multiplexed;
   using namespace tao::pq;

   auto deadline() -> pg_usec_time_t
   {
      return PQgetCurrentTimeUSec() + 10'000'000;
   }

   void forbid_wait( auto& source )
   {
      source.set_timeout( std::chrono::milliseconds::zero() );
      source.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
   }

   void check_reuse( connection& c )
   {
      TEST_ASSERT( c.is_idle() );
      const auto tr = c.direct();
      tr->send( "SELECT 42" );
      operation query{ deadline() };
      while( next_turn( { &query } ) ) {
         if( const auto r = read_result( query, *tr ) ) {
            TEST_ASSERT( r->as< int >() == 42 );
         }
      }
   }

   // Only the observer uses synchronous SQL. Confirm the target actually
   // reached the lock before starting the concurrent operations.
   void block( transaction& observer, transaction& target, operation& query )
   {
      const auto pid = target.connection()->backend_pid();
      observer.execute( "SELECT pg_advisory_xact_lock(17428,$1::integer)", pid );
      target.send( "SELECT pg_advisory_xact_lock(17428,pg_backend_pid())" );
      do {
         TEST_ASSERT( next_turn( { &query } ) && !read_result( query, target ) );
         if( !query.interest ) {
            TEST_FAILED;
         }
      } while( query.interest->write );
      while( !observer.execute( "SELECT EXISTS (SELECT FROM pg_locks WHERE pid=$1 AND locktype='advisory' AND NOT granted)", pid ).as< bool >() ) {
         if( PQgetCurrentTimeUSec() >= query.deadline ) {
            TEST_FAILED;
         }
      }
   }

   void check_deadline_during_stream( connection& target, connection& peer, connection& other )
   {
      forbid_wait( target );
      forbid_wait( peer );
      const auto observer = other.transaction();
      {
         const auto tr = target.direct();
         operation blocked{ deadline() };
         block( *observer, *tr, blocked );
         const auto stream = peer.direct();
         stream->send( "SELECT generate_series(1,64)" );
         stream->set_chunk_mode( { .rows_per_chunk = 1 } );
         operation input{ deadline() };
         int rows = 0;
         while( next_turn( { &blocked, &input } ) ) {
            TEST_ASSERT( !read_result( blocked, *tr ) );
            if( const auto r = read_result( input, *stream ) ) {
               if( r->status() == result_status::tuples_chunk ) {
                  if( r->as< int >() != ++rows ) {
                     TEST_FAILED;
                  }
                  if( rows == 8 ) {
                     // Expire only the waiting operation between local turns.
                     TEST_ASSERT( input.ready() && blocked.interest );
                     blocked.deadline = 0;
                     try {
                        (void)next_turn( { &blocked, &input } );
                        TEST_FAILED;
                     }
                     catch( const std::runtime_error& ) {
                        blocked.finish();
                        target.close();
                     }
                  }
               }
            }
         }
         TEST_ASSERT( ( rows == 64 ) && !target.is_open() );
      }
      observer->rollback();
      check_reuse( peer );
   }

   void check_checkout( connection_pool& pool, connection& other )
   {
      forbid_wait( pool );
      const auto active = internal::complete_attempt( pool.connection_start() );
      const auto pid = internal::complete_attempt( pool.connection_start() )->backend_pid();
      const auto observer = other.transaction();
      {
         const auto tr = active->direct();
         operation blocked{ deadline() };
         block( *observer, *tr, blocked );
         auto idle = pool.connection_start();
         auto opening = pool.connection_start();
         {
            auto abandoned = pool.connection_start();
            TEST_ASSERT( !abandoned.poll() && ( pool.statistics().creating == 2 ) );
         }
         TEST_ASSERT( pool.statistics().creating == 1 );
         const auto reused = idle.poll();
         TEST_ASSERT( reused && ( reused->backend_pid() == pid ) );
         const auto peer = reused->direct();
         peer->send( "SELECT 21 * 2" );
         operation query{ deadline() };
         operation checkout{ deadline() };
         std::shared_ptr< connection > fresh;
         while( !( query.finished && checkout.finished ) && next_turn( { &blocked, &query, &checkout } ) ) {
            TEST_ASSERT( !read_result( blocked, *tr ) );
            if( const auto r = read_result( query, *peer ) ) {
               TEST_ASSERT( r->as< int >() == 42 );
            }
            if( checkout.ready() ) {
               fresh = opening.poll();
               if( fresh ) {
                  checkout.finish();
               }
               else {
                  checkout.wait( opening.interest() );
               }
            }
         }
         TEST_ASSERT( !blocked.finished && fresh && ( fresh->backend_pid() != pid ) );
         const auto during = pool.statistics();
         TEST_ASSERT( ( during.borrowed == 3 ) && ( during.creating == 0 ) );
         check_reuse( *fresh );
         observer->rollback();
         while( next_turn( { &blocked } ) ) {
            (void)read_result( blocked, *tr );
         }
      }
      const auto after = pool.statistics();
      TEST_ASSERT( ( after.idle == 2 ) && ( after.borrowed == 1 ) );
      check_reuse( *active );
   }

   void check_cancel( connection& target, connection& other, connection& peer )
   {
      forbid_wait( target );
      forbid_wait( peer );
      const auto observer = other.transaction();
      const auto tr = internal::complete_attempt( target.transaction_start() );
      auto handle = target.make_cancel_handle();
      operation query{ deadline() };
      block( *observer, *tr, query );
      auto independent = peer.direct();
      independent->send( "SELECT 42" );
      auto cancel = handle.cancel_start();
      operation dispatch{ deadline() };
      operation unrelated{ deadline() };
      while( next_turn( { &query, &dispatch, &unrelated } ) ) {
         if( dispatch.ready() ) {
            if( cancel.poll() ) {
               dispatch.finish();
            }
            else {
               dispatch.wait( cancel.interest() );
            }
         }
         try {
            TEST_ASSERT( !read_result( query, *tr ) );
         }
         catch( const query_canceled& ) {
            query.finish();
         }
         if( const auto r = read_result( unrelated, *independent ) ) {
            TEST_ASSERT( r->as< int >() == 42 );
         }
      }
      TEST_ASSERT( target.transaction_status() == transaction_status::error );
      TEST_ASSERT( internal::complete_attempt( tr->rollback_start() ) );
      observer->rollback();
      check_reuse( target );
      independent.reset();
      check_reuse( peer );
   }

   void check_disconnect( connection_pool& pool, connection& other, connection& peer )
   {
      forbid_wait( pool );
      forbid_wait( peer );
      const auto observer = other.transaction();
      auto independent = peer.direct();
      operation unrelated{ deadline() };
      {
         const auto victim = internal::complete_attempt( pool.connection_start() );
         const auto tr = victim->direct();
         operation query{ deadline() };
         block( *observer, *tr, query );
         independent->send( "SELECT generate_series(1,4096)" );
         independent->set_chunk_mode( { .rows_per_chunk = 16 } );
         TEST_ASSERT( observer->execute( "SELECT pg_terminate_backend($1)", victim->backend_pid() ).as< bool >() );
         int rows = 0;
         while( next_turn( { &query, &unrelated } ) ) {
            try {
               TEST_ASSERT( !read_result( query, *tr ) );
            }
            catch( const admin_shutdown& ) {
               // PostgreSQL may send 57P01 before closing the transport.
               query.finish();
            }
            catch( const connection_error& ) {
               query.finish();
            }
            if( const auto r = read_result( unrelated, *independent ) ) {
               for( const auto row : *r ) {
                  if( row.as< int >() != ++rows ) {
                     TEST_FAILED;
                  }
               }
            }
         }
         TEST_ASSERT( !query.interest && !victim->is_open() && ( rows == 4096 ) );
      }
      observer->rollback();
      TEST_ASSERT( pool.statistics().total() == 0 );
      check_reuse( *internal::complete_attempt( pool.connection_start() ) );
      independent.reset();
      check_reuse( peer );
   }

   void check_backpressure( connection& sink, connection& source, connection& peer, connection& other )
   {
      sink.execute( "CREATE TEMP TABLE slow_sink (value text)" );
      sink.execute( "CREATE FUNCTION pg_temp.slow_insert() RETURNS trigger LANGUAGE plpgsql AS $$ "
                    "BEGIN PERFORM pg_advisory_xact_lock(17429,pg_backend_pid()); RETURN NEW; END $$" );
      sink.execute( "CREATE TRIGGER slow_insert BEFORE INSERT ON slow_sink FOR EACH ROW EXECUTE FUNCTION pg_temp.slow_insert()" );
      const auto observer = other.transaction();
      observer->execute( "SELECT pg_advisory_xact_lock(17429,$1::integer)", sink.backend_pid() );
      observer->execute( "SELECT pg_advisory_xact_lock(17429,$1::integer)", source.backend_pid() );
      forbid_wait( sink );
      forbid_wait( source );
      forbid_wait( peer );
      {
         auto writer = table_writer::start( sink.direct(), "COPY slow_sink FROM STDIN" );
         internal::complete_attempt( writer );
         writer.insert( "first" );
         internal::complete_attempt( writer );
         writer.insert( std::string( 8 * 1024 * 1024, 'x' ) );
         TEST_ASSERT( !writer.poll() && writer.interest().read && writer.interest().write );
         operation output{ deadline() };
         output.wait( writer.interest() );

         // Hold back the final row so no relative server speeds can let
         // the large stream finish before the short query.
         const auto stream = source.direct();
         stream->send( "SELECT generate_series(1,65536) UNION ALL SELECT 65537 FROM pg_advisory_xact_lock(17429,pg_backend_pid())" );
         stream->set_chunk_mode( { .rows_per_chunk = 32 } );
         const auto short_query = peer.direct();
         short_query->send( "SELECT 42" );
         operation input{ deadline() };
         operation query{ deadline() };
         int rows = 0;
         bool released = false;
         while( next_turn( { &output, &input, &query } ) ) {
            if( output.ready() ) {
               if( const auto count = writer.try_commit() ) {
                  TEST_ASSERT( released && ( *count == 2 ) );
                  output.finish();
               }
               else {
                  output.wait( writer.interest() );
               }
            }
            if( const auto r = read_result( input, *stream ) ) {
               for( const auto row : *r ) {
                  if( row.as< int >() != ++rows ) {
                     TEST_FAILED;
                  }
               }
            }
            if( const auto r = read_result( query, *short_query ) ) {
               TEST_ASSERT( !input.finished && !output.finished && ( r->as< int >() == 42 ) );
            }
            if( !released && ( rows >= 1024 ) && query.finished ) {
               TEST_ASSERT( !output.finished && !input.finished );
               observer->rollback();
               released = true;
            }
         }
         TEST_ASSERT( released && ( rows == 65537 ) );
      }
      check_reuse( sink );
      check_reuse( source );
      check_reuse( peer );
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto other = connection::create( info );
      check_deadline_during_stream( *connection::create( info ), *connection::create( info ), *other );
      check_checkout( *connection_pool::create( info, { .max_connections = 4 } ), *other );
      check_cancel( *connection::create( info ), *other, *connection::create( info ) );
      check_disconnect( *connection_pool::create( info, { .max_connections = 1 } ), *other, *connection::create( info ) );
      check_backpressure( *connection::create( info ), *connection::create( info ), *connection::create( info ), *other );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
