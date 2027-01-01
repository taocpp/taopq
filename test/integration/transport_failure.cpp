// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   enum class fault
   {
      none,
      flush,
      flush_pending,
      input,
      send_prepared,
      chunk_mode,
      cancel_create,
      cancel_start,
      pipeline_entry,
      pipeline_sync,
      forbid_pipeline_sync,
      separator
   };

   fault inject = fault::none;
   std::string sync_diagnostic;
}  // namespace

extern "C" auto taopq_test_cancel_create( PGconn* c ) -> PGcancelConn*
{
   if( inject == fault::cancel_create ) {
      inject = fault::none;
      return nullptr;
   }
   return PQcancelCreate( c );
}

extern "C" auto taopq_test_cancel_start( PGcancelConn* c ) -> int
{
   if( inject == fault::cancel_start ) {
      inject = fault::none;
      return 0;
   }
   return PQcancelStart( c );
}

extern "C" auto taopq_test_send_prepared( PGconn* c, const char* name, int count, const char* const* values, const int* lengths, const int* formats, int format ) -> int
{
   if( inject == fault::send_prepared ) {
      inject = fault::none;
      return PQsendQuery( c, nullptr );
   }
   return PQsendQueryPrepared( c, name, count, values, lengths, formats, format );
}

extern "C" auto taopq_test_chunk_mode( PGconn* c, int rows ) -> int
{
   if( inject == fault::chunk_mode ) {
      inject = fault::none;
      return 0;
   }
   return PQsetChunkedRowsMode( c, rows );
}

extern "C" auto taopq_test_enter_pipeline( PGconn* c ) -> int
{
   if( inject == fault::pipeline_entry ) {
      inject = fault::none;
      return PQsendQuery( c, nullptr );
   }
   return PQenterPipelineMode( c );
}

extern "C" auto taopq_test_flush( PGconn* c ) -> int
{
   if( inject == fault::flush ) {
      inject = fault::none;
      return -1;
   }
   if( inject == fault::flush_pending ) {
      inject = fault::none;
      return 1;
   }
   return PQflush( c );
}

extern "C" auto taopq_test_pipeline_sync( PGconn* c ) -> int
{
   if( inject == fault::forbid_pipeline_sync ) {
      TEST_FAILED;
   }
   const auto result = PQpipelineSync( c );
   if( inject == fault::pipeline_sync ) {
      // Simulate failure after libpq has queued the synchronization point.
      TEST_ASSERT( result == 1 );
      TEST_ASSERT( PQsendQuery( c, nullptr ) == 0 );
      sync_diagnostic = PQerrorMessage( c );
      TEST_ASSERT( !sync_diagnostic.empty() );
      inject = fault::none;
      return 0;
   }
   return result;
}

extern "C" auto taopq_test_consume( PGconn* c ) -> int
{
   if( ( inject == fault::input ) || ( inject == fault::separator ) ) {
      inject = fault::none;
      return 0;
   }
   return PQconsumeInput( c );
}

extern "C" auto taopq_test_busy( PGconn* c ) -> int
{
   // Make an already received result and its separator arrive separately.
   if( inject == fault::separator ) {
      return 1;
   }
   return PQisBusy( c );
}

namespace
{
   using namespace tao::pq;
   using internal::expect;

   void check_dispatch_failure( cancel_handle handle )
   {
      inject = fault::cancel_start;
      try {
         (void)handle.cancel_start();
         TEST_FAILED;
      }
      catch( const error& e ) {
         TEST_ASSERT( std::string_view( e.what() ).starts_with( "PQcancelStart() failed: " ) );
      }
      TEST_ASSERT( inject == fault::none );
      expect< std::logic_error >( [ & ] { handle.cancel(); } );
   }

   void check_native_failures( connection& c )
   {
      auto query = c.execute_start( "SELECT 42" );
      inject = fault::cancel_create;
      expect< error >( [ & ] { return query.make_cancel_handle(); } );
      TEST_ASSERT( inject == fault::none );
      TEST_ASSERT( internal::complete_attempt( query ).as< int >() == 42 );

      check_dispatch_failure( c.make_cancel_handle() );

      // Manual submission leaves the pending response with the caller.
      auto tr = c.direct();
      tr->send( "SELECT 42" );
      inject = fault::chunk_mode;
      expect< error >( [ & ] { tr->set_chunk_mode( { .rows_per_chunk = 2 } ); } );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );
      tr.reset();

      inject = fault::pipeline_entry;
      try {
         (void)c.pipeline();
         TEST_FAILED;
      }
      catch( const connection_error& e ) {
         TEST_ASSERT( !c.error_message().empty() && ( e.what() == ( "PQenterPipelineMode() failed: " + c.error_message() ) ) );
      }
      TEST_ASSERT( ( inject == fault::none ) && ( c.pipeline_status() == pipeline_status::off ) );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_try_flush( connection& c )
   {
      int status = -1;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.flush.result = [ & ]( const auto&, const int result ) { status = result; };
      c.set_log_handler( logger );

      TEST_ASSERT( c.try_flush() );
      TEST_ASSERT( status == 0 );

      // Simulate backpressure independently of socket buffer sizes.
      inject = fault::flush_pending;
      TEST_ASSERT( !c.try_flush() );
      TEST_ASSERT( ( status == 1 ) && ( inject == fault::none ) );
      TEST_ASSERT( c.try_flush() );
      TEST_ASSERT( status == 0 );
      c.set_log_handler( nullptr );
   }

   void check_copy_submission( connection& c )
   {
      const auto id = c.prepare( "copy_out", "COPY (SELECT 42) TO STDOUT" );
      auto tr = c.transaction();
      const auto fail = [ & ] {
         inject = fault::send_prepared;
         expect< connection_error >( [ & ] { return table_reader::start( tr, id ); } );
         TEST_ASSERT( inject == fault::none );
      };
      fail();
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );

      // Dropping the last owner during submission must not cause a blocking rollback.
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query_prepared.before = [ & ]( const auto&... ) { tr.reset(); };
      c.set_log_handler( logger );
      fail();
      TEST_ASSERT( !tr && !c.is_open() );
   }

   void check_copy_flush( connection& c, const fault failure )
   {
      c.execute( "CREATE TEMP TABLE copy_flush (value text)" );
      table_writer writer( c.direct(), "COPY copy_flush FROM STDIN" );
      // The final block and its row terminator would exceed the 1 MiB budget.
      const std::string block( 64 * 1024, 'x' );
      for( int i = 0; i < 15; ++i ) {
         writer.insert_raw( block );
      }
      inject = failure;
      if( failure == fault::flush ) {
         expect< connection_error >( [ & ] { writer.insert( block ); } );
         TEST_ASSERT( ( inject == fault::none ) && !c.is_open() );
         expect< std::logic_error >( [ & ] { return writer.finish(); } );
         return;
      }
      bool waited = false;
      c.set_poll_callback( [ &, poll = c.poll_callback() ]( auto interest, auto timeout ) {
         TEST_ASSERT( interest.read && interest.write );
         waited = true;
         expect< std::logic_error >( [ & ] { writer.abort(); } );
         return poll( interest, timeout );
      } );
      writer.insert( block );
      c.reset_poll_callback();
      TEST_ASSERT( ( inject == fault::none ) && waited );
      TEST_ASSERT( writer.finish() == 1 );
      TEST_ASSERT( c.execute( "SELECT value = repeat($1, 16) FROM copy_flush", block ).as< bool >() );
   }

   void check_copy_end_flush( connection& c, const bool abort )
   {
      c.execute( "CREATE TEMP TABLE copy_end_flush (id integer)" );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      auto writer = table_writer::start( c.direct(), "COPY copy_end_flush FROM STDIN" );
      internal::complete_attempt( writer );
      writer.insert( 42 );

      // Stall the flush only after libpq accepts the marker. Resuming must not send it again.
      bool sent = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.put_copy_end.before = [ & ]( const auto&, const bool failed ) {
         TEST_ASSERT( !sent && ( failed == abort ) );
      };
      logger->connection.put_copy_end.result = [ & ]( const auto&, const int result ) {
         if( result == 1 ) {
            sent = true;
            inject = fault::flush_pending;
         }
      };
      c.set_log_handler( logger );

      const auto finish = [ & ] {
         if( abort ) {
            return writer.try_abort();
         }
         const auto count = writer.try_finish();
         TEST_ASSERT( !count || ( *count == 1 ) );
         return count.has_value();
      };
      TEST_ASSERT( !finish() );
      TEST_ASSERT( sent && ( inject == fault::none ) );
      TEST_ASSERT( writer.interest().read && writer.interest().write );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      do {
         internal::wait_for_interest( writer.interest(), deadline );
      } while( !finish() );
      c.reset_log_handler();
      expect< std::logic_error >( [ & ] { return writer.interest(); } );
      const auto rows = internal::complete_attempt( c.execute_start( "SELECT id FROM copy_end_flush" ) );
      TEST_ASSERT( abort ? rows.empty() : ( rows.as< int >() == 42 ) );
   }

   void check_manual( connection_pool& pool, const fault failure )
   {
      auto c = pool.connection();
      const auto pid = c->backend_pid();
      const bool write = ( failure == fault::flush );
      std::string events;
      const auto logger = std::make_shared< tao::pq::log >();
      auto& io = write ? logger->connection.flush : logger->connection.consume_input;
      io.before = [ & ]( const auto& ) {
         events += 'B';
         expect< std::logic_error >( [ & ] { c->consume_input(); } );
         TEST_ASSERT( c->is_open() );
      };
      io.result = [ & ]( const auto&, const int result ) {
         TEST_ASSERT( result == ( write ? -1 : 0 ) );
         events += 'R';
      };
      logger->connection.invalidated = [ & ]( const auto& source ) {
         TEST_ASSERT( !source.underlying_raw_ptr() );
         events += 'I';
      };
      c->set_log_handler( logger );
      // Seed a real, localized libpq error without sending SQL.
      TEST_ASSERT( PQsendQuery( c->underlying_raw_ptr(), nullptr ) == 0 );
      const auto native = c->error_message();
      TEST_ASSERT( !native.empty() );
      inject = failure;
      // An inline catch makes Clang report the backend PID used after the exception as a dead store.
      const auto check_error = [ & ] {
         try {
            if( write ) {
               (void)c->try_flush();
            }
            else {
               c->consume_input();
            }
            TEST_FAILED;
         }
         catch( const connection_error& e ) {
            const std::string_view message = e.what();
            TEST_ASSERT( message.contains( write ? "PQflush" : "PQconsumeInput" ) );
            TEST_ASSERT( message.contains( native ) );
         }
      };
      check_error();
      TEST_ASSERT( ( inject == fault::none ) && ( events == "BRI" ) );
      TEST_ASSERT( !c->is_open() && !c->underlying_raw_ptr() );
      expect< connection_error >( [ & ] { return c->try_flush(); } );
      expect< connection_error >( [ & ] { c->consume_input(); } );
      c->close();
      TEST_ASSERT( events == "BRI" );
      c.reset();
      TEST_ASSERT( pool.statistics().total() == 0 );
      TEST_ASSERT( pool.connection()->backend_pid() != pid );
   }

   void check_disconnect( connection& c, connection& other )
   {
      int invalidations = 0;
      std::string diagnostic;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.consume_input.result = [ & ]( const connection& source, const int result ) {
         if( result == 0 ) {
            diagnostic = source.error_message();
            TEST_ASSERT( !diagnostic.empty() && ( diagnostic == PQerrorMessage( source.underlying_raw_ptr() ) ) );
         }
      };
      logger->connection.invalidated = [ & ]( const auto& ) { ++invalidations; };
      c.set_log_handler( logger );
      TEST_ASSERT( other.execute( "SELECT pg_terminate_backend($1)", c.backend_pid() ).as< bool >() );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      try {
         while( true ) {
            internal::wait_for_interest( { c.socket(), true, false }, deadline );
            c.consume_input();
         }
      }
      catch( const connection_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ).contains( "PQconsumeInput" ) );
         TEST_ASSERT( !diagnostic.empty() && std::string_view( e.what() ).contains( diagnostic ) );
      }
      TEST_ASSERT( ( invalidations == 1 ) && !c.underlying_raw_ptr() );
      TEST_ASSERT( c.error_message().empty() );
   }

   void check_query_disconnect( connection& c, connection& other )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17424, $1::integer)", c.backend_pid() );
      bool received = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* r ) {
         if( r && PQresultErrorField( r, PG_DIAG_SQLSTATE ) ) {
            received = true;
         }
      };
      c.set_log_handler( logger );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      const auto tr = c.direct();
      tr->send( "SELECT pg_advisory_xact_lock(17424, pg_backend_pid())" );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !c.try_flush() ) {
         internal::wait_for_interest( { c.socket(), true, true }, deadline );
         c.consume_input();
      }
      TEST_ASSERT( blocker->execute( "SELECT pg_terminate_backend($1)", c.backend_pid() ).as< bool >() );
      try {
         while( !tr->try_get_result() ) {
            internal::wait_for_interest( { c.socket(), true, false }, deadline );
            c.consume_input();
         }
         TEST_FAILED;
      }
      catch( const admin_shutdown& e ) {
         TEST_ASSERT( received && ( e.sqlstate == "57P01" ) && e.diagnostics.message_primary );
      }
      catch( const connection_error& ) {
         // The transport can close before libpq delivers the server error.
         TEST_ASSERT( !received );
      }
      TEST_ASSERT( !c.underlying_raw_ptr() );
      blocker->rollback();
   }

   void check_query_interest( connection& c, connection& other )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17424, $1::integer)", c.backend_pid() );
      auto query = c.execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17424, pg_backend_pid())" );
      inject = fault::flush_pending;
      TEST_ASSERT( !query.poll() );
      TEST_ASSERT( query.interest().read && query.interest().write );
      TEST_ASSERT( !query.poll() );
      const auto before = query.interest();
      TEST_ASSERT( before.read && !before.write );

      // The injected failure occurs before libpq can send a cancellation.
      check_dispatch_failure( query.make_cancel_handle() );
      const auto after = query.interest();
      TEST_ASSERT( ( after.socket == before.socket ) && after.read && !after.write );
      TEST_ASSERT( c.is_open() && !query.poll() );
      blocker->rollback();
      TEST_ASSERT( internal::complete_attempt( query ).as< int >() == 42 );
      TEST_ASSERT( internal::complete_attempt( c.execute_start( "SELECT 7" ) ).as< int >() == 7 );
   }

   void check_buffered_chunk( connection& c )
   {
      auto stream = c.stream_start( { .rows_per_chunk = 1 }, "SELECT generate_series(1, 2)" );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      const auto next = [ & ] {
         while( true ) {
            if( auto r = stream.poll_next() ) {
               return std::move( *r );
            }
            internal::wait_for_interest( stream.interest(), deadline );
         }
      };
      TEST_ASSERT( next().as< int >() == 1 );

      // Buffer the next result without taking it from libpq. The two rows
      // may have arrived together or in separate reads.
      auto* raw = c.underlying_raw_ptr();
      while( PQisBusy( raw ) ) {
         internal::wait_for_interest( { c.socket(), true, false }, deadline );
         TEST_ASSERT( PQconsumeInput( raw ) == 1 );
      }

      inject = fault::input;
      const auto chunk = stream.poll_next();
      TEST_ASSERT( chunk && ( chunk->status() == result_status::tuples_chunk ) && ( chunk->as< int >() == 2 ) );
      TEST_ASSERT( inject == fault::input );
      inject = fault::none;

      TEST_ASSERT( next().status() == result_status::tuples_ok );
   }

   void check_unexpected_sync( connection& c )
   {
      const auto pl = c.pipeline();
      // Inject an untracked marker where taoPQ expects a command response.
      TEST_ASSERT( PQpipelineSync( c.underlying_raw_ptr() ) == 1 );
      pl->send( "SELECT 42" );
      pl->sync();
      expect< connection_error >( [ & ] { return pl->get_result(); } );
      TEST_ASSERT( !c.is_open() );
   }

   void check_pipeline_abandonment( connection& c, const bool read_result )
   {
      auto pl = c.pipeline();
      pl->send( "SELECT 42" );
      if( read_result ) {
         pl->send_flush_request();
         TEST_ASSERT( pl->get_result().as< int >() == 42 );
      }

      // Even after the last result, an implicit sync could commit a partial group.
      inject = fault::forbid_pipeline_sync;
      pl.reset();
      inject = fault::none;
      TEST_ASSERT( !c.is_open() );
   }

   void check_failure( connection& c, const auto& operation )
   {
      int invalidations = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.invalidated = [ & ]( const auto& ) { ++invalidations; };
      c.set_log_handler( logger );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      operation( c );
      TEST_ASSERT( ( inject == fault::none ) && ( invalidations == 1 ) && !c.underlying_raw_ptr() );
   }

   void advance( auto& attempt )
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !attempt.poll() ) {
         if( inject != fault::separator ) {
            internal::wait_for_interest( attempt.interest(), deadline );
         }
         TEST_ASSERT( PQgetCurrentTimeUSec() < deadline );
      }
   }

   template< typename E >
   void check_sql_error( connection& c, const std::string_view state, const auto& operation )
   {
      const auto logger = std::make_shared< tao::pq::log >();
      bool received = false;
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* r ) {
         if( r && ( PQresultStatus( r ) == PGRES_FATAL_ERROR ) ) {
            received = true;
            inject = fault::separator;
         }
      };
      c.set_log_handler( logger );
      c.set_poll_callback( [ poll = c.poll_callback() ]( auto interest, auto timeout ) {
         return ( inject == fault::separator ) ? poll::status::readable : poll( interest, timeout );
      } );
      try {
         operation( c );
         TEST_FAILED;
      }
      catch( const E& e ) {
         TEST_ASSERT( ( e.sqlstate == state ) && e.diagnostics.message_primary );
      }
      TEST_ASSERT( received && ( inject == fault::none ) && !c.underlying_raw_ptr() );
   }

   void check_confirmed_commit( connection& c, const bool rejection )
   {
      const auto tr = c.transaction();
      if( rejection ) {
         tr->execute( "CREATE TEMP TABLE rejected (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
         tr->execute( "INSERT INTO rejected VALUES (1), (1)" );
      }
      std::string events;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_result.result = []( const auto&, const PGresult* r ) {
         if( r ) {
            inject = fault::separator;
         }
      };
      logger->connection.invalidated = [ & ]( const auto& ) { events += 'I'; };
      logger->transaction.commit_cleanup_failed = [ & ]( const auto& ) { events += 'C'; };
      logger->transaction.commit_outcome_unknown = []( const auto& ) { TEST_FAILED; };
      c.set_log_handler( logger );
      auto attempt = tr->commit_start();
      if( rejection ) {
         expect< unique_violation >( [ & ] { advance( attempt ); } );
      }
      else {
         advance( attempt );
      }
      TEST_ASSERT( ( events == "IC" ) && ( inject == fault::none ) && !tr->connection() && !c.underlying_raw_ptr() );
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto pool = connection_pool::create( info, { .max_connections = 1 } );
      check_try_flush( *connection::create( info ) );
      check_native_failures( *pool->connection() );
      check_unexpected_sync( *pool->connection() );
      for( const bool read_result : { false, true } ) {
         check_pipeline_abandonment( *pool->connection(), read_result );
      }
      check_copy_submission( *connection::create( info ) );
      check_copy_flush( *connection::create( info ), fault::flush_pending );
      check_copy_flush( *connection::create( info ), fault::flush );
      check_copy_end_flush( *connection::create( info ), false );
      check_copy_end_flush( *connection::create( info ), true );
      check_manual( *pool, fault::flush );
      check_manual( *pool, fault::input );
      check_disconnect( *pool->connection(), *connection::create( info ) );
      check_query_disconnect( *pool->connection(), *connection::create( info ) );
      check_query_interest( *pool->connection(), *connection::create( info ) );
      check_buffered_chunk( *pool->connection() );
      check_confirmed_commit( *pool->connection(), false );
      check_confirmed_commit( *pool->connection(), true );

      check_failure( *pool->connection(), []( connection& c ) {
         const auto tr = c.direct();
         inject = fault::chunk_mode;
         expect< error >( [ & ] { return tr->stream_start( { .rows_per_chunk = 2 }, "SELECT 1" ); } );
      } );
      for( const auto failure : { fault::flush, fault::input } ) {
         check_failure( *pool->connection(), [ failure ]( connection& c ) {
            auto stream = c.stream_start( { .rows_per_chunk = 2 }, "SELECT 1" );
            inject = failure;
            expect< connection_error >( [ & ] { return stream.poll_next(); } );
            expect( [ & ] { return stream.interest(); } );
         } );
         check_failure( *pool->connection(), [ failure ]( connection& c ) {
            auto query = c.execute_start( "SELECT 1" );
            inject = failure;
            expect< connection_error >( [ & ] { return query.poll(); } );
            expect< std::logic_error >( [ & ] { return query.interest(); } );
         } );
      }
      check_failure( *pool->connection(), []( connection& c ) {
         const auto tr = c.direct();
         tr->send( "SELECT 1" );
         inject = fault::flush;
         expect< connection_error >( [ & ] { return c.try_flush(); } );
         expect< connection_error >( [ & ] { return tr->try_get_result(); } );
      } );
      check_failure( *pool->connection(), []( connection& c ) {
         inject = fault::input;
         expect< connection_error >( [ & ] { c.read_and_dispatch_notifications(); } );
      } );
      check_failure( *pool->connection(), []( connection& c ) {
         const auto pl = c.pipeline();
         pl->send( "SELECT 42" );
         inject = fault::pipeline_sync;
         try {
            pl->sync();
            TEST_FAILED;
         }
         catch( const connection_error& e ) {
            TEST_ASSERT( e.what() == ( "PQpipelineSync() failed: " + sync_diagnostic ) );
         }
         TEST_ASSERT( !c.is_open() );
         expect< connection_error >( [ & ] { pl->consume_sync(); } );
      } );
      check_failure( *pool->connection(), []( connection& c ) {
         auto attempt = c.prepare_start( "transport", "SELECT 1" );
         inject = fault::flush;
         expect< connection_error >( [ & ] { return attempt.poll(); } );
         expect< std::logic_error >( [ & ] { return attempt.interest(); } );
      } );
      check_failure( *pool->connection(), []( connection& c ) {
         auto reader = table_reader::start( c.direct(), "COPY (SELECT 1) TO STDOUT" );
         inject = fault::input;
         expect< connection_error >( [ & ] { return reader.poll(); } );
         expect< std::logic_error >( [ & ] { return reader.interest(); } );
      } );
      check_failure( *pool->connection(), []( connection& c ) {
         const auto tr = internal::complete_attempt( c.transaction_start() );
         auto attempt = tr->commit_start();
         inject = fault::flush;
         try {
            (void)attempt.poll();
            TEST_FAILED;
         }
         catch( const transaction_outcome_unknown& e ) {
            expect< connection_error >( [ & ] { std::rethrow_if_nested( e ); } );
         }
      } );

      check_sql_error< division_by_zero >( *pool->connection(), "22012", []( connection& c ) { c.execute( "SELECT 1 / 0" ); } );
      check_sql_error< division_by_zero >( *pool->connection(), "22012", []( connection& c ) {
         auto query = c.execute_start( "SELECT 1 / 0" );
         advance( query );
      } );
      check_sql_error< undefined_table >( *pool->connection(), "42P01", []( connection& c ) {
         auto attempt = c.prepare_start( "transport", "SELECT * FROM pg_catalog.taopq_missing_relation" );
         advance( attempt );
      } );
      check_sql_error< division_by_zero >( *pool->connection(), "22012", []( connection& c ) {
         const auto tr = c.direct();
         tr->send( "SELECT 1 / 0" );
         const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
         while( !tr->try_get_result() ) {
            if( inject == fault::none ) {
               internal::wait_for_interest( { c.socket(), true, !c.try_flush() }, deadline );
            }
            c.consume_input();
         }
      } );
      check_sql_error< division_by_zero >( *pool->connection(), "22012", []( connection& c ) {
         auto reader = table_reader::start( c.direct(), "COPY (SELECT 1 / 0) TO STDOUT" );
         advance( reader );
         const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
         while( !reader.try_drain() ) {
            if( inject != fault::separator ) {
               internal::wait_for_interest( reader.interest(), deadline );
            }
            TEST_ASSERT( PQgetCurrentTimeUSec() < deadline );
         }
      } );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
