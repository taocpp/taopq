// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using internal::expect;

   static_assert( std::is_same_v< decltype( std::declval< transaction& >().try_get_result() ), std::optional< result > > );
   static_assert( std::is_same_v< decltype( std::declval< pipeline& >().try_get_result() ), std::optional< result > > );

   void forbid_wait( connection& c )
   {
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
   }

   void read_input( connection& c, const bool write, const pg_usec_time_t deadline )
   {
      if( ( PQgetCurrentTimeUSec() >= deadline ) || ( PQsocketPoll( c.socket(), true, write, deadline ) != 1 ) ) {
         throw std::runtime_error( "nonblocking query timed out" );
      }
      c.consume_input();
   }

   auto next( auto& tr ) -> result
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      const auto c = tr.connection();
      while( true ) {
         const bool write = !c->try_flush();
         if( auto r = tr.try_get_result() ) {
            return *r;
         }
         read_input( *c, write, deadline );
      }
   }

   void check_cursor( connection& c )
   {
      forbid_wait( c );
      const auto tr = internal::complete_attempt( c.transaction_start() );
      tr->send( "DECLARE numbers NO SCROLL CURSOR FOR SELECT generate_series(1, $1::integer)", 3 );
      TEST_ASSERT( next( *tr ).status() == result_status::command_ok );
      tr->send( "FETCH FORWARD 2 FROM numbers" );
      TEST_ASSERT( next( *tr ).size() == 2 );
      tr->send( "SELECT 42" );
      TEST_ASSERT( next( *tr ).as< int >() == 42 );
      tr->send( "FETCH NEXT FROM numbers" );
      TEST_ASSERT( next( *tr ).as< int >() == 3 );
      tr->send( "FETCH NEXT FROM numbers" );
      TEST_ASSERT( next( *tr ).empty() );
      tr->send( "CLOSE numbers" );
      TEST_ASSERT( next( *tr ).status() == result_status::command_ok );
      TEST_ASSERT( internal::complete_attempt( tr->commit_start() ) );
   }

   void check_queries( connection& c )
   {
      const auto id = c.prepare( "sum_int", "SELECT $1::integer + $2::integer" );
      forbid_wait( c );
      const auto tr = c.direct();
      expect< std::logic_error >( [ & ] { return tr->try_get_result(); } );
      expect< std::logic_error >( [ & ] { return tr->get_result(); } );
      static_assert( noexcept( tr->has_pending_result() ) );
      TEST_ASSERT( !tr->has_pending_result() );
      tr->send( "SELECT $1", std::array{ oid::int4, oid::text } );
      TEST_ASSERT( next( *tr ).type( 0 ) == oid::oid_array );
      tr->send( id, 11, 31 );
      TEST_ASSERT( !tr->try_get_result() );
      TEST_ASSERT( !tr->try_get_result() );
      TEST_ASSERT( tr->has_pending_result() );
      std::optional< result > response;
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !response ) {
         const bool write = !c.try_flush();
         response = tr->try_get_result();
         if( !response ) {
            read_input( c, write, deadline );
         }
      }
      TEST_ASSERT( response->as< int >() == 42 );
      TEST_ASSERT( !tr->has_pending_result() );
      tr->send( "SELECT 42 WHERE false" );
      response = tr->try_get_result();
      TEST_ASSERT( !response );
      const auto empty = next( *tr );
      TEST_ASSERT( empty.empty() && ( empty.columns() == 1 ) );
      tr->send( "SELECT length($1::text)", std::string( 4 * 1024 * 1024, 'x' ) );
      TEST_ASSERT( next( *tr ).as< int >() == ( 4 * 1024 * 1024 ) );
      tr->send( "SELECT 1 / 0" );
      try {
         (void)next( *tr );
         TEST_FAILED;
      }
      catch( const division_by_zero& e ) {
         TEST_ASSERT( ( e.sqlstate == "22012" ) && e.diagnostics.message_primary );
      }
      expect< std::logic_error >( [ & ] { return tr->try_get_result(); } );
      tr->send( "SELECT 42" );
      TEST_ASSERT( ( next( *tr ).as< int >() == 42 ) && c.is_idle() );
   }

   void check_streams( connection& c )
   {
      forbid_wait( c );
      const auto tr = c.direct();
      for( const int chunk_size : { 1, 2 } ) {
         for( const bool fail : { false, true } ) {
            tr->send( "SELECT 12 / i FROM generate_series(3, $1::integer, -1) i", fail ? 0 : 1 );
            tr->set_chunk_mode( { .rows_per_chunk = chunk_size } );
            expect< std::logic_error >( [ & ] { return tr->pipeline(); } );
            const auto first = next( *tr );
            TEST_ASSERT( first.status() == result_status::tuples_chunk );
            TEST_ASSERT( tr->has_pending_result() );
            TEST_ASSERT( first.size() == static_cast< std::size_t >( chunk_size ) );
            if( chunk_size == 1 ) {
               TEST_ASSERT( next( *tr ).as< int >() == 6 );
            }
            // On failure libpq discards the last incomplete chunk.
            if( !fail || ( chunk_size == 1 ) ) {
               TEST_ASSERT( next( *tr ).as< int >() == 12 );
            }
            if( fail ) {
               expect< division_by_zero >( [ & ] { return next( *tr ); } );
            }
            else {
               const auto last = next( *tr );
               TEST_ASSERT( last.empty() && ( last.status() == result_status::tuples_ok ) );
            }
            TEST_ASSERT( !tr->has_pending_result() );
            TEST_ASSERT( c.is_idle() );
            const auto logger = std::make_shared< tao::pq::log >();
            logger->connection.enter_pipeline_mode.before = []( const auto& ) { TEST_FAILED; };
            logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
            c.set_log_handler( logger );
            expect< std::logic_error >( [ & ] { return tr->pipeline(); } );
            TEST_ASSERT( c.is_idle() && ( c.pipeline_status() == pipeline_status::off ) );
            c.reset_log_handler();

            tr->send( "SELECT 42" );
            TEST_ASSERT( next( *tr ).as< int >() == 42 );
            const auto pl = tr->pipeline();
            pl->send( "SELECT generate_series(1, 3)" );
            pl->sync();
            const auto rows = next( *pl );
            TEST_ASSERT( ( rows.status() == result_status::tuples_ok ) && ( rows.size() == 3 ) );
            TEST_ASSERT( next( *pl ).status() == result_status::pipeline_sync );
            pl->finish();
         }
      }
   }

   void check_pipeline( connection& c )
   {
      c.execute( "CREATE TEMP TABLE deferred_nb (i integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      forbid_wait( c );
      const auto pl = c.pipeline();
      pl->send( "SELECT 1" );
      pl->send_flush_request();
      TEST_ASSERT( next( *pl ).as< int >() == 1 );
      pl->send( "SELECT 1 / 0" );
      pl->send( "SELECT 2" );
      pl->sync();
      pl->send( "INSERT INTO deferred_nb VALUES (1), (1)" );
      pl->sync();
      pl->send( "" );
      pl->send( "SELECT generate_series(3, 4)" );
      pl->sync();
      expect< std::logic_error >( [ & ] { pl->consume_sync(); } );
      expect< division_by_zero >( [ & ] { return next( *pl ); } );
      expect< std::logic_error >( [ & ] { pl->consume_sync(); } );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_aborted );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_sync );
      expect< std::logic_error >( [ & ] { pl->consume_sync(); } );
      TEST_ASSERT( next( *pl ).status() == result_status::command_ok );
      expect< unique_violation >( [ & ] { return next( *pl ); } );
      TEST_ASSERT( pl->has_pending_result() );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_sync );
      expect< error >( [ & ] { return next( *pl ); } );
      pl->set_chunk_mode( { .rows_per_chunk = 1 } );
      TEST_ASSERT( next( *pl ).as< int >() == 3 );
      expect< std::logic_error >( [ & ] { pl->consume_sync(); } );
      TEST_ASSERT( next( *pl ).as< int >() == 4 );
      TEST_ASSERT( next( *pl ).empty() );
      c.reset_timeout();
      c.reset_poll_callback();
      pl->consume_sync();
      pl->send( "SELECT 5" );
      pl->send( "SELECT 6" );
      pl->sync();
      TEST_ASSERT( pl->get_result().as< int >() == 5 );
      expect< std::logic_error >( [ & ] { pl->consume_sync(); } );
      TEST_ASSERT( next( *pl ).as< int >() == 6 );
      pl->consume_sync();
      pl->finish();
      TEST_ASSERT( c.is_idle() );
   }

   void check_pipeline_streaming_error( connection& c )
   {
      forbid_wait( c );
      const auto pl = c.pipeline();
      pl->send( "SELECT 10 / i FROM generate_series(2, 0, -1) i" );
      pl->send( "SELECT 42" );
      pl->sync();
      pl->send( "SELECT 43" );
      pl->sync();
      pl->set_chunk_mode( { .rows_per_chunk = 2 } );

      const auto chunk = next( *pl );
      TEST_ASSERT( chunk.status() == result_status::tuples_chunk );
      TEST_ASSERT( chunk.as_container< std::vector< int > >() == std::vector< int >{ 5, 10 } );

      // The SQL error completes the streamed command.
      // The next response belongs to the skipped command.
      expect< division_by_zero >( [ & ] { return next( *pl ); } );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_aborted );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_sync );
      TEST_ASSERT( next( *pl ).as< int >() == 43 );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_sync );
      pl->finish();
      TEST_ASSERT( c.is_idle() );
   }

   // Model a single one-shot registration. Returning false without arming
   // the socket posts a continuation for the next turn of the loop.
   struct test_loop
   {
      std::optional< socket_interest > registration;

      auto run( const auto& advance ) -> int
      {
         const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
         int continuations = 0;
         bool ready = false;
         while( !advance( ready ) ) {
            const auto interest = std::exchange( registration, std::nullopt );
            if( PQgetCurrentTimeUSec() >= deadline ) {
               throw std::runtime_error( "event loop timed out" );
            }
            ready = interest.has_value();
            if( interest ) {
               internal::wait_for_interest( *interest, deadline );
            }
            else {
               ++continuations;
            }
         }
         TEST_ASSERT( !registration );
         return continuations;
      }

      auto results( auto& tr, const auto& process ) -> int
      {
         auto& c = *tr.connection();
         return run( [ & ]( const bool ready ) {
            if( ready ) {
               c.consume_input();
            }
            const bool write = !c.try_flush();
            // A budget of one forces a yield regardless of packet boundaries.
            if( const auto r = tr.try_get_result() ) {
               return process( *r );
            }
            registration = socket_interest{ c.socket(), true, write };
            return false;
         } );
      }
   };

   void check_readiness( connection& c )
   {
      forbid_wait( c );
      test_loop loop;
      const auto tr = c.direct();
      tr->send( "SELECT repeat('x', 2097152)" );
      loop.results( *tr, []( const result& r ) {
         TEST_ASSERT( r.as< std::string >() == std::string( 2097152, 'x' ) );
         return true;
      } );

      for( const int chunk_size : { 1, 31 } ) {
         tr->send( "SELECT generate_series(1, 8192)" );
         tr->set_chunk_mode( { .rows_per_chunk = chunk_size } );
         int rows = 0;
         const auto turns = loop.results( *tr, [ & ]( const result& r ) {
            if( r.status() == result_status::tuples_ok ) {
               return true;
            }
            if( r.status() != result_status::tuples_chunk ) {
               TEST_FAILED;
            }
            for( const auto row : r ) {
               if( row.as< int >() != ++rows ) {
                  TEST_FAILED;
               }
            }
            return false;
         } );
         TEST_ASSERT( ( rows == 8192 ) && ( turns >= ( 8192 / chunk_size ) ) );
      }

      tr->send( "SELECT 1 / 0" );
      expect< division_by_zero >( [ & ] { loop.results( *tr, []( const result& ) { return true; } ); } );
      TEST_ASSERT( !loop.registration && c.is_idle() );
      const auto pl = tr->pipeline();
      for( int i = 0; i < 64; ++i ) {
         pl->send( "SELECT $1::integer", i );
      }
      pl->sync();
      int received = 0;
      const auto turns = loop.results( *pl, [ & ]( const result& r ) {
         if( r.status() == result_status::pipeline_sync ) {
            return true;
         }
         TEST_ASSERT( r.as< int >() == received );
         ++received;
         return false;
      } );
      TEST_ASSERT( ( received == 64 ) && ( turns == received ) );
      pl->finish();

      auto reader = table_reader::start( tr, "COPY (SELECT i, repeat('x', 1024) FROM generate_series(1, 4096) i) TO STDOUT" );
      loop.run( [ & ]( bool ) {
         if( reader.poll() ) {
            return true;
         }
         loop.registration = reader.interest();
         return false;
      } );
      int rows = 0;
      const auto copies = loop.run( [ & ]( bool ) {
         switch( reader.try_get_row() ) {
            case copy_read_status::pending:
               loop.registration = reader.interest();
               return false;
            case copy_read_status::row:
               if( ( reader.row().get< int >( 0 ) != ++rows ) || ( reader.row().get< std::string >( 1 ).size() != 1024 ) ) {
                  TEST_FAILED;
               }
               return false;
            case copy_read_status::done:
               return true;
         }
         TEST_FAILED;
      } );
      TEST_ASSERT( ( copies == rows ) && ( rows == 4096 ) && c.is_idle() );
   }

   enum class completion
   {
      success,
      failure,
      blocking,
      abandon,
      disconnect,
      close
   };

   void check_competing_commands( connection& c, const std::shared_ptr< transaction >& tr )
   {
      expect< std::logic_error >( [ & ] { tr->send( "SELECT 0" ); } );
      expect< std::logic_error >( [ & ] { tr->execute( "SELECT 0" ); } );
      expect< std::logic_error >( [ & ] { return c.prepare( "busy", "SELECT 0" ); } );
      expect< std::logic_error >( [ & ] { return c.describe( "busy" ); } );
      expect< std::logic_error >( [ & ] { c.deallocate( "busy" ); } );
      expect< std::logic_error >( [ & ] { return c.prepare_start( "busy", "SELECT 0" ); } );
      expect< std::logic_error >( [ & ] { return c.describe_start( "busy" ); } );
      expect< std::logic_error >( [ & ] { return c.deallocate_start( "busy" ); } );
      expect< std::logic_error >( [ & ] { return tr->pipeline(); } );
      expect< std::logic_error >( [ & ] { return tr->subtransaction(); } );
      expect< std::logic_error >( [ & ] { return tr->subtransaction_start(); } );
      expect< std::logic_error >( [ & ] { return table_reader::start( tr, "COPY (SELECT 0) TO STDOUT" ); } );
      expect< std::logic_error >( [ & ] { return table_writer::start( tr, "COPY t FROM STDIN" ); } );
      expect< std::logic_error >( [ & ] { tr->commit(); } );
      expect< std::logic_error >( [ & ] { return tr->commit_start(); } );
   }

   void check_partial( connection& c, connection& other, const completion action )
   {
      c.execute( "SET client_min_messages = notice" );
      c.execute( "CREATE TEMP TABLE partial_nb (fail boolean)" );
      // A notice flushes CommandComplete before the deferred trigger waits for the other session.
      c.execute( "CREATE FUNCTION pg_temp.hold_response() RETURNS trigger LANGUAGE plpgsql AS $$ "
                 "BEGIN RAISE NOTICE 'waiting'; PERFORM pg_advisory_xact_lock(17421,pg_backend_pid()); "
                 "IF NEW.fail THEN RAISE EXCEPTION 'late failure' USING ERRCODE = '40001'; END IF; RETURN NEW; END $$" );
      c.execute( "CREATE CONSTRAINT TRIGGER hold_response AFTER INSERT ON partial_nb "
                 "DEFERRABLE INITIALLY DEFERRED FOR EACH ROW EXECUTE FUNCTION pg_temp.hold_response()" );
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17421, $1::integer)", c.backend_pid() );
      forbid_wait( c );
      bool received = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* r ) {
         if( r && ( PQresultStatus( r ) == PGRES_TUPLES_OK ) ) {
            TEST_ASSERT( !received );
            received = true;
         }
      };
      c.set_log_handler( logger );
      bool notice_seen = false;
      c.set_notice_handler( [ & ]( const notice& ) { notice_seen = true; } );
      auto tr = c.direct();
      tr->send( "INSERT INTO partial_nb VALUES ($1) RETURNING 42", action == completion::failure );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !notice_seen ) {
         const bool write = !c.try_flush();
         TEST_ASSERT( !tr->try_get_result() );
         if( !notice_seen ) {
            read_input( c, write, deadline );
         }
      }
      TEST_ASSERT( received && !tr->try_get_result() );
      TEST_ASSERT( tr->has_pending_result() );
      expect< std::logic_error >( [ & ] { tr->commit(); } );
      if( action == completion::abandon ) {
         tr.reset();
         TEST_ASSERT( !c.is_open() );
      }
      if( action == completion::close ) {
         c.close();
         TEST_ASSERT( !tr->has_pending_result() );
         expect< connection_error >( [ & ] { return tr->try_get_result(); } );
      }
      if( action == completion::disconnect ) {
         // Only terminate the backend opened for this case, while it is still blocked.
         TEST_ASSERT( blocker->execute( "SELECT pg_terminate_backend($1)", c.backend_pid() ).as< bool >() );
         expect< error >( [ & ] { return next( *tr ); } );
         TEST_ASSERT( !c.is_open() );
         expect< connection_error >( [ & ] { return tr->try_get_result(); } );
      }
      blocker->rollback();
      if( action == completion::failure ) {
         expect< serialization_failure >( [ & ] { return next( *tr ); } );
      }
      if( action == completion::success ) {
         // PQisBusy can parse ReadyForQuery before taoPQ returns the saved result.
         while( c.is_busy() ) {
            read_input( c, false, deadline );
         }
         TEST_ASSERT( c.is_idle() );
         check_competing_commands( c, tr );
         TEST_ASSERT( next( *tr ).as< int >() == 42 );
         c.reset_log_handler();
         tr->send( "SELECT 43" );
         TEST_ASSERT( next( *tr ).as< int >() == 43 );
      }
      if( action == completion::blocking ) {
         c.reset_timeout();
         c.reset_poll_callback();
         TEST_ASSERT( tr->get_result().as< int >() == 42 );
      }
      TEST_ASSERT( !c.is_open() || c.is_idle() );
   }

   void check_partial_rollback( connection_pool& pool, const bool nested, const bool nonblocking )
   {
      auto c = pool.connection();
      const auto pid = c->backend_pid();
      const auto parent = c->transaction();
      const auto tr = nested ? parent->subtransaction() : parent;
      forbid_wait( *c );

      // Explicit transactions have no deferred commit trigger between the
      // command and its separator. Substitute a fresh response to force a split.
      bool substituted = false;
      auto* raw = c->underlying_raw_ptr();
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* r ) {
         if( r && !substituted ) {
            substituted = true;
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "SELECT 0" ) == 1 );
         }
      };
      c->set_log_handler( logger );
      tr->send( "SELECT 42" );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !substituted ) {
         TEST_ASSERT( !tr->try_get_result() );
         if( !substituted ) {
            read_input( *c, !c->try_flush(), deadline );
         }
      }
      c->reset_log_handler();
      // Remove only the substitute result. Let is_busy() parse ReadyForQuery.
      const std::unique_ptr< PGresult, decltype( &PQclear ) > extra( PQgetResult( raw ), &PQclear );
      TEST_ASSERT( extra && ( PQresultStatus( extra.get() ) == PGRES_TUPLES_OK ) );
      while( c->is_busy() ) {
         read_input( *c, false, deadline );
      }
      TEST_ASSERT( c->transaction_status() == transaction_status::in_transaction );
      expect< std::logic_error >( [ & ] { tr->require_database_transaction(); } );
      check_competing_commands( *c, tr );
      expect< std::logic_error >( [ & ] { return large_object::create( tr ); } );
      TEST_ASSERT( tr->has_pending_result() );
      if( nonblocking ) {
         auto rollback = tr->rollback_start();
         TEST_ASSERT( !tr->has_pending_result() );
         TEST_ASSERT( internal::complete_attempt( rollback ) );
      }
      else {
         c->reset_poll_callback();
         c->reset_timeout();
         tr->rollback();
      }
      TEST_ASSERT( !tr->has_pending_result() );
      if( nested ) {
         parent->send( "SELECT 43" );
         TEST_ASSERT( next( *parent ).as< int >() == 43 );
         TEST_ASSERT( internal::complete_attempt( parent->rollback_start() ) );
      }
      TEST_ASSERT( c->is_idle() );
      c.reset();
      TEST_ASSERT( pool.statistics().idle == 1 );
      const auto reused = pool.connection();
      TEST_ASSERT( reused->backend_pid() == pid );
      const auto direct = reused->direct();
      direct->send( "SELECT 44" );
      TEST_ASSERT( next( *direct ).as< int >() == 44 );
   }

   void check_notifications( connection& c )
   {
      c.listen( "taopq_nonblocking" );
      int calls = 0;
      c.set_notification_handler( "taopq_nonblocking", [ & ]( const auto& n ) {
         TEST_ASSERT( std::string_view( n.payload() ) == "hello" );
         ++calls;
         expect< std::logic_error >( [ & ] { c.close(); } );
         throw std::runtime_error( "delivery failed" );
      } );
      forbid_wait( c );
      const auto pl = c.pipeline();
      pl->send( "SELECT pg_notify('taopq_nonblocking', 'hello')" );
      pl->sync();
      pl->send( "SELECT 42" );
      pl->sync();
      TEST_ASSERT( next( *pl ).status() == result_status::tuples_ok );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_sync );
      TEST_ASSERT( next( *pl ).as< int >() == 42 );
      TEST_ASSERT( next( *pl ).status() == result_status::pipeline_sync );
      pl->finish();
      TEST_ASSERT( ( calls == 1 ) && c.take_notification_exception() && !c.take_notification_exception() );
   }

   void check_close( connection_pool& pool )
   {
      {
         const auto c = pool.connection();
         const auto tr = c->transaction();
         forbid_wait( *c );
         tr->send( "SELECT 42" );
         int closed = 0;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.invalidated = [ & ]( const connection& source ) {
            ++closed;
            TEST_ASSERT( !source.is_open() );
            expect< std::logic_error >( [ & ] { c->close(); } );
         };
         c->set_log_handler( logger );
         c->close();
         c->close();
         TEST_ASSERT( ( closed == 1 ) && !c->underlying_raw_ptr() );
         expect< connection_error >( [ & ] { return c->socket(); } );
         expect< connection_error >( [ & ] { tr->set_chunk_mode( { .rows_per_chunk = 1 } ); } );
         expect< connection_error >( [ & ] { return tr->try_get_result(); } );
         expect< connection_error >( [ & ] { return tr->get_result(); } );
      }
      TEST_ASSERT( pool.statistics().idle == 0 );
      {
         const auto c = pool.connection();
         const auto pl = c->pipeline();
         forbid_wait( *c );
         pl->send( "SELECT 42" );
         pl->sync();
         c->close();
         expect< connection_error >( [ & ] { return pl->try_get_result(); } );
      }
      TEST_ASSERT( pool.statistics().idle == 0 );
      {
         const auto c = pool.connection();
         const table_reader reader( c->direct(), "COPY (SELECT 1) TO STDOUT" );
         forbid_wait( *c );
         c->close();
      }
      TEST_ASSERT( pool.statistics().idle == 0 );
      {
         const auto c = pool.connection();
         c->execute( "CREATE TEMP TABLE nb_data (i integer)" );
         const table_writer writer( c->direct(), "COPY nb_data FROM STDIN" );
         forbid_wait( *c );
         c->close();
      }
      TEST_ASSERT( pool.statistics().idle == 0 );
      for( const bool input : { false, true } ) {
         const auto c = pool.connection();
         c->execute( "CREATE TEMP TABLE nb_data (i integer)" );
         forbid_wait( *c );
         const auto tr = c->direct();
         tr->send( input ? "COPY nb_data FROM STDIN" : "COPY nb_data TO STDOUT" );
         try {
            std::ignore = next( *tr );
            TEST_FAILED;
         }
         catch( const error& e ) {
            TEST_ASSERT( std::string_view( e.what() ).contains( "unexpected COPY response during nonblocking result retrieval, connection closed" ) );
         }
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( pool.statistics().idle == 0 );
   }

   void check_lifetime( connection_pool& pool )
   {
      {
         auto tr = pool.connection()->direct();
         forbid_wait( *tr->connection() );
         tr->send( "SELECT 42" );
         TEST_ASSERT( ( pool.statistics().borrowed == 1 ) && !tr->try_get_result() );
         const auto r = next( *tr );
         tr.reset();
         const auto stats = pool.statistics();
         TEST_ASSERT( ( stats.borrowed == 0 ) && ( stats.idle == 1 ) && ( r.as< int >() == 42 ) );
      }
      for( const bool direct : { false, true } ) {
         const auto c = pool.connection();
         const auto tr = direct ? c->direct() : c->transaction();
         forbid_wait( *c );
         tr->send( "SELECT 42" );
         const auto logger = std::make_shared< tao::pq::log >();
         bool checked = false;
         logger->connection.is_busy.before = [ & ]( const auto& ) {
            expect< std::logic_error >( [ & ] { return tr->try_get_result(); } );
            expect< std::logic_error >( [ & ] { c->close(); } );
            checked = true;
         };
         c->set_log_handler( logger );
         TEST_ASSERT( !tr->try_get_result() && checked );
         c->reset_log_handler();
         TEST_ASSERT( next( *tr ).as< int >() == 42 );
         TEST_ASSERT( internal::complete_attempt( tr->rollback_start() ) );
         TEST_ASSERT( c->is_idle() );
      }
   }

   void check_resume( connection& c )
   {
      const auto tr = c.direct();
      tr->send( "SELECT 42" );
      c.set_poll_callback( []( auto, auto ) -> poll::status { throw std::runtime_error( "interrupted" ); } );
      expect< std::runtime_error >( [ & ] { return tr->get_result(); } );
      forbid_wait( c );
      TEST_ASSERT( next( *tr ).as< int >() == 42 );
      tr->commit();
      expect< std::logic_error >( [ & ] { return tr->try_get_result(); } );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_queries( *connection::create( info ) );
      check_cursor( *connection::create( info ) );
      check_streams( *connection::create( info ) );
      check_pipeline( *connection::create( info ) );
      check_pipeline_streaming_error( *connection::create( info ) );
      check_readiness( *connection::create( info ) );
      check_notifications( *connection::create( info ) );
      check_resume( *connection::create( info ) );
      const auto pool = connection_pool::create( info );
      check_close( *pool );
      check_lifetime( *pool );
      for( const bool nested : { false, true } ) {
         for( const bool nonblocking : { false, true } ) {
            check_partial_rollback( *pool, nested, nonblocking );
         }
      }
      const auto other = connection::create( info );
      for( const auto action : { completion::success, completion::failure, completion::blocking, completion::abandon, completion::disconnect, completion::close } ) {
         check_partial( *connection::create( info ), *other, action );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
