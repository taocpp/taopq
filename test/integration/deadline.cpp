// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using namespace std::chrono_literals;
   using internal::complete_attempt;
   using time_point = std::chrono::steady_clock::time_point;
   constexpr auto expired = time_point::min();

   static_assert( std::is_same_v< decltype( &connection::timeout ), std::optional< std::chrono::milliseconds > ( connection::* )() const noexcept > );
   static_assert( std::is_same_v< decltype( &connection_pool::timeout ), std::optional< std::chrono::milliseconds > ( connection_pool::* )() const noexcept > );

   static_assert( std::is_same_v< decltype( std::declval< const connection& >().deadline() ), std::optional< time_point > > );
   static_assert( noexcept( std::declval< connection& >().set_deadline( expired ) ) );
   static_assert( noexcept( std::declval< connection& >().reset_deadline() ) );
   static_assert( noexcept( std::declval< const connection& >().deadline() ) );

   static_assert( std::is_same_v< decltype( &transaction::get_result ), result ( transaction::* )() > );
   static_assert( std::is_same_v< decltype( &transaction::consume_pipeline_sync ), void ( transaction::* )() > );
   static_assert( std::is_same_v< decltype( &pipeline::consume_sync ), void ( pipeline::* )() > );

   void expect_timeout( const auto& operation )
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const timeout_reached& ) {
         return;
      }
   }

   void check_settings( connection& c )
   {
      TEST_ASSERT( !c.deadline() );
      const auto limit = std::chrono::steady_clock::now() + 1h;
      c.set_deadline( limit );
      const auto logger = std::make_shared< tao::pq::log >();
      int results = 0;
      logger->connection.get_result.before = [ & ]( const auto&, const auto end ) {
         TEST_ASSERT( end == limit );
         ++results;
      };
      int waits = 0;
      logger->connection.wait = [ & ]( const auto&, auto, const auto end ) {
         TEST_ASSERT( end == limit );
         ++waits;
      };
      c.set_log_handler( logger );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
      c.reset_log_handler();
      TEST_ASSERT( ( results == 2 ) && ( waits > 0 ) );

      results = 0;
      c.set_timeout( std::chrono::milliseconds::max() );
      logger->connection.send_query.before = [ & ]( const auto&... ) {
         c.set_deadline( expired );
         c.reset_timeout();
      };
      c.set_log_handler( logger );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( ( results == 2 ) && ( c.deadline() == expired ) && !c.timeout() );
      expect_timeout( [ & ] { c.execute( "SELECT 1" ); } );
      c.reset_log_handler();
      c.reset_deadline();
   }

   void check_retrieval( connection& c )
   {
      const auto limit = std::chrono::steady_clock::now() + 1h;
      c.set_deadline( limit );
      const auto logger = std::make_shared< tao::pq::log >();
      const auto pl = c.pipeline();
      pl->send( "SELECT 1" );
      pl->send( "SELECT 2" );
      pl->send( "SELECT 3" );
      pl->sync();

      // Changing the timeout during the first read affects only the next call.
      c.set_timeout( 1min );
      int reads = 0;
      std::optional< time_point > observed;
      logger->connection.get_result.before = [ & ]( const auto&, const auto end ) {
         if( ++reads == 1 ) {
            c.set_timeout( 2min );
         }
         // The result and its trailing separator share the same deadline.
         if( observed ) {
            TEST_ASSERT( end == *observed );
         }
         observed = end;
      };
      c.set_log_handler( logger );
      const auto check_relative = [ & ]( const int value, const auto timeout ) {
         observed.reset();
         const auto before = std::chrono::steady_clock::now();
         TEST_ASSERT( pl->get_result().as< int >() == value );
         TEST_ASSERT( observed && ( *observed >= ( before + timeout ) ) && ( *observed <= ( std::chrono::steady_clock::now() + timeout ) ) );
      };
      check_relative( 1, 1min );
      check_relative( 2, 2min );

      // The earlier absolute limit now applies to the result and both markers.
      c.set_timeout( 2h );
      observed.reset();
      TEST_ASSERT( pl->get_result().as< int >() == 3 );
      pl->consume_sync();
      TEST_ASSERT( ( reads == 7 ) && ( observed == limit ) && ( c.deadline() == limit ) );
      pl->finish();

      const auto tr = c.direct();
      c.enter_pipeline_mode();
      c.pipeline_sync();
      tr->consume_pipeline_sync();
      TEST_ASSERT( ( reads == 8 ) && ( observed == limit ) && ( c.deadline() == limit ) );
      c.exit_pipeline_mode();
      c.reset_log_handler();
      c.reset_deadline();
      TEST_ASSERT( !c.deadline() && ( c.timeout() == 2h ) );
      c.reset_timeout();
   }

   struct slow_parameter
   {
      time_point limit;

      [[nodiscard]] auto to_taopq() const -> int
      {
         std::this_thread::sleep_until( limit );
         return 42;
      }
   };

   void check_submission( connection& c )
   {
      c.execute( "CREATE TEMP TABLE deadline_test (id integer)" );
      const auto id = c.prepare( "add_row", "INSERT INTO deadline_test VALUES ($1)" );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      logger->connection.send_query_prepared.before = []( const auto&... ) { TEST_FAILED; };
      c.set_log_handler( logger );
      c.set_deadline( expired );
      expect_timeout( [ & ] { c.execute( "INSERT INTO deadline_test VALUES (1)" ); } );
      expect_timeout( [ & ] { return c.prepare( "other", "SELECT 1" ); } );
      expect_timeout( [ & ] { return c.describe( id ); } );
      expect_timeout( [ & ] { c.deallocate( id ); } );
      expect_timeout( [ & ] { return c.transaction(); } );
      expect_timeout( [ & ] { const table_reader reader( c.direct(), "COPY deadline_test TO STDOUT" ); } );
      expect_timeout( [ & ] { const table_writer writer( c.direct(), "COPY deadline_test FROM STDIN" ); } );
      c.direct()->commit();
      c.direct()->rollback();
      const auto limit = std::chrono::steady_clock::now() + 10ms;
      c.set_deadline( limit );
      expect_timeout( [ & ] { c.execute( id, slow_parameter{ limit } ); } );
      c.reset_log_handler();
      c.reset_deadline();
      TEST_ASSERT( c.execute( "SELECT * FROM deadline_test" ).empty() );
      c.execute( id, 42 );
      c.deallocate( id );
   }

   void check_transaction( connection& c )
   {
      const auto direct = c.direct();
      c.set_deadline( expired );
      expect_timeout( [ & ] { return direct->subtransaction(); } );
      c.reset_deadline();
      TEST_ASSERT( direct->execute( "SELECT 42" ).as< int >() == 42 );
      direct->commit();

      const auto tr = c.transaction();
      c.set_deadline( expired );
      expect_timeout( [ & ] { return tr->subtransaction(); } );
      expect_timeout( [ & ] { tr->commit(); } );
      TEST_ASSERT( c.transaction_status() == transaction_status::in_transaction );
      c.reset_deadline();
      const auto child = tr->subtransaction();
      c.set_deadline( expired );
      expect_timeout( [ & ] { child->commit(); } );
      c.reset_deadline();
      child->rollback();
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );

      // Let the deadline pass between the send logger and the native call.
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = [ & ]( const auto&... ) { std::this_thread::sleep_until( *c.deadline() ); };
      logger->connection.send_query.result = []( const auto&... ) { TEST_FAILED; };
      c.set_log_handler( logger );
      c.set_deadline( std::chrono::steady_clock::now() + 10ms );
      expect_timeout( [ & ] { tr->commit(); } );
      c.reset_log_handler();
      c.reset_deadline();
      tr->rollback();
      TEST_ASSERT( c.is_idle() );
   }

   void check_commit( const std::string& info, const bool confirmed )
   {
      const auto c = connection::create( info );
      const auto tr = c->transaction();
      bool injected = false;
      const auto logger = std::make_shared< tao::pq::log >();
      if( confirmed ) {
         logger->connection.get_result.result = [ & ]( const auto&, const PGresult* result ) {
            if( result && !injected ) {
               auto* raw = c->underlying_raw_ptr();
               TEST_ASSERT( PQgetResult( raw ) == nullptr );
               TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
               injected = true;
            }
         };
      }
      c->set_log_handler( logger );
      c->set_deadline( std::chrono::steady_clock::now() + 1min );
      c->set_poll_callback( [ &, poller = c->poll_callback() ]( auto interest, auto ms ) {
         TEST_ASSERT( ( ms > 0ms ) && ( ms <= 1min ) );
         return ( confirmed && !injected ) ? poller( interest, ms ) : poll::status::timeout;
      } );
      if( confirmed ) {
         tr->commit();
         TEST_ASSERT( injected );
      }
      else {
         try {
            tr->commit();
            TEST_FAILED;
         }
         catch( const transaction_outcome_unknown& e ) {
            expect_timeout( [ & ] { std::rethrow_if_nested( e ); } );
         }
      }
      TEST_ASSERT( !c->is_open() && !tr->connection() );
   }

   void check_cleanup( const std::string& info )
   {
      for( const bool automatic : { false, true } ) {
         const auto c = connection::create( info );
         bool logged = false;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->transaction.destructor_rollback_failed = [ & ]( const auto& ) { logged = true; };
         c->set_log_handler( logger );
         {
            const auto tr = c->transaction();
            c->set_deadline( expired );
            if( !automatic ) {
               expect_timeout( [ & ] { tr->rollback(); } );
            }
         }
         TEST_ASSERT( !c->is_open() && ( logged == automatic ) );
      }
   }

   void check_wait( const std::string& info, connection& other )
   {
      const auto holder = other.transaction();
      holder->execute( "SELECT pg_advisory_xact_lock(832159, $1)", other.backend_pid() );
      const auto c = connection::create( info );
      const auto tr = c->direct();
      tr->send( "SELECT pg_advisory_xact_lock(832159, $1)", other.backend_pid() );
      c->set_timeout( 1min );
      c->set_deadline( std::chrono::steady_clock::now() + 20ms );
      expect_timeout( [ & ] { return tr->get_result(); } );
      TEST_ASSERT( !c->is_open() );
      holder->rollback();
   }

   void check_streams( const std::string& info )
   {
      for( const bool single : { false, true } ) {
         const auto c = connection::create( info );
         const auto tr = c->direct();
         tr->send( "SELECT generate_series(1,10)" );
         if( single ) {
            tr->set_single_row_mode();
         }
         else {
            tr->set_chunk_mode( { .rows_per_chunk = 2 } );
         }
         TEST_ASSERT( !tr->get_result().empty() );
         c->set_deadline( expired );
         expect_timeout( [ & ] { return tr->get_result(); } );
         TEST_ASSERT( !c->is_open() );
      }
      const auto c = connection::create( info );
      const auto pl = c->pipeline();
      pl->sync();
      c->set_deadline( expired );
      expect_timeout( [ & ] { pl->consume_sync(); } );
      TEST_ASSERT( !c->is_open() );

      const auto manual = connection::create( info );
      const auto tr = manual->direct();
      manual->enter_pipeline_mode();
      manual->pipeline_sync();
      manual->set_deadline( expired );
      expect_timeout( [ & ] { tr->consume_pipeline_sync(); } );
      TEST_ASSERT( !manual->is_open() );
   }

   void check_copy( const std::string& info )
   {
      const auto check_reader = [ & ]( const auto& action ) {
         const auto c = connection::create( info );
         {
            table_reader reader( c->direct(), "COPY (SELECT generate_series(1,10)) TO STDOUT" );
            TEST_ASSERT( reader.get_row() );
            c->set_deadline( expired );
            action( reader );
         }
         TEST_ASSERT( !c->is_open() );
      };
      check_reader( []( table_reader& reader ) { expect_timeout( [ & ] { return reader.get_row(); } ); } );
      check_reader( []( table_reader& reader ) {
         expect_timeout( [ & ] { reader.drain(); } );
         TEST_ASSERT( !reader.has_row() );
         reader.drain();
      } );
      check_reader( []( table_reader& ) { /* Drain on destruction. */ } );

      const auto check_writer = [ & ]( const auto& action ) {
         const auto c = connection::create( info );
         c->execute( "CREATE TEMP TABLE items (id integer)" );
         {
            table_writer writer( c->direct(), "COPY items FROM STDIN" );
            writer.insert( 1 );
            c->set_deadline( expired );
            action( writer );
         }
         TEST_ASSERT( !c->is_open() );
      };
      check_writer( []( table_writer& writer ) { expect_timeout( [ & ] { writer.insert( 2 ); } ); } );
      check_writer( []( table_writer& writer ) { expect_timeout( [ & ] { writer.abort(); } ); } );
      check_writer( []( table_writer& writer ) { expect_timeout( [ & ] { writer.commit(); } ); } );
      check_writer( []( table_writer& ) { /* Abort on destruction. */ } );
   }

   void check_nonblocking( connection& c )
   {
      c.set_deadline( expired );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      const auto id = complete_attempt( c.prepare_start( "answer", "SELECT 42" ) );
      const auto tr = complete_attempt( c.transaction_start() );
      tr->send( id );
      const auto limit = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         const bool write = !c.try_flush();
         if( const auto r = tr->try_get_result() ) {
            TEST_ASSERT( r->as< int >() == 42 );
            break;
         }
         internal::wait_for_interest( { c.socket(), true, write }, limit );
         c.consume_input();
      }
      auto reader = table_reader::start( tr, "COPY (SELECT 1) TO STDOUT" );
      complete_attempt( reader );
      while( !reader.try_drain() ) {
         internal::wait_for_interest( reader.interest(), limit );
      }
      TEST_ASSERT( complete_attempt( tr->commit_start() ) );
      const auto direct = c.direct();
      direct->send( id );
      expect_timeout( [ & ] { return direct->get_result(); } );
      TEST_ASSERT( !c.is_open() );
   }

   void check_pool( const std::string& info )
   {
      for( const auto policy : { session_reset::preserve, session_reset::discard_all } ) {
         const auto pool = connection_pool::create( info, { .initialize = []( connection& c ) { c.set_deadline( expired ); }, .reset = policy } );
         auto c = pool->connection();
         TEST_ASSERT( !c->deadline() );
         const auto pid = c->backend_pid();
         c->set_deadline( expired );
         c.reset();
         c = complete_attempt( pool->connection_start() );
         TEST_ASSERT( !c->deadline() && ( c->backend_pid() == pid ) );
         c->set_deadline( expired );
         c.reset();
         TEST_ASSERT( pool->execute( "SELECT pg_backend_pid()" ).as< int >() == pid );
      }
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto c = connection::create( info );
      check_settings( *c );
      check_retrieval( *c );
      check_submission( *c );
      check_transaction( *c );
      check_commit( info, false );
      check_commit( info, true );
      check_cleanup( info );
      check_wait( info, *c );
      check_streams( info );
      check_copy( info );
      check_nonblocking( *c );
      check_pool( info );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
