// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/transaction_attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   template< typename T >
   constexpr bool valid_attempt = !std::is_default_constructible_v< T > && !std::is_copy_constructible_v< T > && !std::is_copy_assignable_v< T > && std::is_nothrow_move_constructible_v< T > && std::is_nothrow_move_assignable_v< T > && std::is_nothrow_destructible_v< T >;

   static_assert( valid_attempt< transaction_attempt > );
   static_assert( valid_attempt< transaction_finish_attempt > );

   template< typename E = std::logic_error >
   void expect( const auto& operation )
   {
      try {
         (void)operation();
      }
      catch( const E& ) {
         return;
      }
      TEST_FAILED;
   }

   void inactive( auto& attempt )
   {
      expect( [ & ] { return attempt.poll(); } );
      expect( [ & ] { return attempt.socket(); } );
      expect( [ & ] { return attempt.wait_for_write(); } );
   }

   using internal::complete_transaction_attempt;

   void forbid_wait( connection& c )
   {
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( int, bool, int ) -> poll::status { TEST_FAILED; } );
   }

   void check_control( connection& c )
   {
      c.execute( "BEGIN" );
      expect( [ & ] { return c.transaction_start(); } );
      c.execute( "ROLLBACK" );
      c.enter_pipeline_mode();
      expect( [ & ] { return c.transaction_start(); } );
      c.exit_pipeline_mode();
      c.retry_transaction( []( const std::shared_ptr< transaction >& tr ) {
         expect( [ & ] { return tr->commit_start(); } );
         expect( [ & ] { return tr->rollback_start(); } );
      } );

      auto start = c.transaction_start( access_mode::read_only, isolation_level::serializable );
      TEST_ASSERT( start.socket() == c.socket() );
      expect( [ & ] { return c.direct(); } );
      expect( [ & ] { return c.transaction_start(); } );
      expect( [ & ] { return c.flush(); } );
      expect( [ & ] { return c.is_busy(); } );
      expect( [ & ] { c.consume_input(); } );
      expect( [ & ] { c.enter_pipeline_mode(); } );
      expect( [ & ] { return c.prepare( "p", "SELECT 1" ); } );
      auto moved = std::move( start );
      inactive( start );
      const auto tr = complete_transaction_attempt( moved );
      inactive( moved );
      TEST_ASSERT( tr->execute( "SHOW transaction_isolation" ).as< std::string >() == "serializable" );
      TEST_ASSERT( tr->execute( "SHOW transaction_read_only" ).as< std::string >() == "on" );
      c.enter_pipeline_mode();
      expect( [ & ] { return tr->commit_start(); } );
      expect( [ & ] { return tr->rollback_start(); } );
      c.exit_pipeline_mode();

      auto child_start = tr->subtransaction_start();
      expect( [ & ] { tr->rollback(); } );
      const auto child = complete_transaction_attempt( child_start );
      expect( [ & ] { return tr->commit_start(); } );
      auto release = child->commit_start();
      expect( [ & ] { child->send( "SELECT 1" ); } );
      expect( [ & ] { return child->try_get_result(); } );
      expect( [ & ] { return child->get_result(); } );
      expect( [ & ] { return child->pipeline(); } );
      expect( [ & ] { return child->subtransaction_start(); } );
      expect( [ & ] { child->commit(); } );
      expect( [ & ] { return child->rollback_start(); } );
      expect( [ & ] { tr->execute( "SELECT 1" ); } );
      auto finish = std::move( release );
      inactive( release );
      TEST_ASSERT( complete_transaction_attempt( finish ) );
      inactive( finish );
      TEST_ASSERT( !child->connection() );

      const auto aborted = complete_transaction_attempt( tr->subtransaction_start() );
      expect< division_by_zero >( [ & ] { aborted->execute( "SELECT 1 / 0" ); } );
      expect( [ & ] { return aborted->commit_start(); } );
      TEST_ASSERT( complete_transaction_attempt( aborted->rollback_start() ) );
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
      forbid_wait( c );
      TEST_ASSERT( complete_transaction_attempt( tr->commit_start() ) );
      TEST_ASSERT( c.is_idle() );
      TEST_ASSERT( !tr->connection() );
      const auto parent = complete_transaction_attempt( c.transaction_start( isolation_level::read_committed ) );
      const auto nested = complete_transaction_attempt( parent->subtransaction_start() );
      nested->send( "SELECT 1 / 0" );
      TEST_ASSERT( complete_transaction_attempt( nested->rollback_start() ) );
      parent->send( "SELECT generate_series(1,1000)" );
      parent->set_chunk_mode( 10 );
      expect( [ & ] { return parent->commit_start(); } );
      TEST_ASSERT( complete_transaction_attempt( parent->rollback_start() ) );
      TEST_ASSERT( c.is_idle() );
   }

   void check_direct( connection& c )
   {
      const auto direct = c.direct();
      direct->send( "SELECT 1" );
      expect( [ & ] { return direct->rollback_start(); } );
      expect( [ & ] { return direct->commit_start(); } );
      TEST_ASSERT( direct->get_result().as< int >() == 1 );
      forbid_wait( c );
      const auto tr = complete_transaction_attempt( direct->subtransaction_start() );
      TEST_ASSERT( c.transaction_status() == transaction_status::in_transaction );
      TEST_ASSERT( complete_transaction_attempt( tr->commit_start() ) );
      auto local = direct->rollback_start();
      TEST_ASSERT( !local.wait_for_write() && local.poll() );
      inactive( local );
      TEST_ASSERT( c.direct()->commit_start().poll() );
      const auto copy = complete_transaction_attempt( c.transaction_start() );
      copy->send( "COPY (SELECT 1) TO STDOUT" );
      expect( [ & ] { complete_transaction_attempt( copy->rollback_start() ); } );
      TEST_ASSERT( !c.is_open() );
   }

   void check_commit( connection& c, const bool rejection, const bool extra )
   {
      c.execute( "CREATE TEMP TABLE deferred_test (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      const auto tr = complete_transaction_attempt( c.transaction_start() );
      if( rejection ) {
         tr->execute( "INSERT INTO deferred_test VALUES (1), (1)" );
      }
      bool cleanup = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.commit_cleanup_failed = [ & ]( const auto& ) { cleanup = true; };
      logger->transaction.commit_outcome_unknown = []( const auto& ) { TEST_FAILED; };
      if( extra ) {
         logger->connection.get_result.result = [ &, injected = false ]( const auto&, const PGresult* r ) mutable {
            if( r && !injected ) {
               injected = true;
               auto* raw = c.underlying_raw_ptr();
               TEST_ASSERT( PQgetResult( raw ) == nullptr );
               TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
            }
         };
      }
      c.set_log_handler( logger );
      forbid_wait( c );
      auto attempt = tr->commit_start();
      try {
         TEST_ASSERT( complete_transaction_attempt( attempt ) && !rejection );
      }
      catch( const unique_violation& e ) {
         TEST_ASSERT( rejection && e.sqlstate == "23505" && e.diagnostics.table_name == "deferred_test" );
      }
      inactive( attempt );
      TEST_ASSERT( !tr->connection() && cleanup == extra && c.is_idle() == !extra );
      c.reset_log_handler();
   }

   void check_start_failure( connection& c )
   {
      forbid_wait( c );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.result = [ & ]( const auto&, int ) {
         // Substitute a server error for the START TRANSACTION response.
         auto* raw = c.underlying_raw_ptr();
         PQclear( PQgetResult( raw ) );
         TEST_ASSERT( PQgetResult( raw ) == nullptr );
         TEST_ASSERT( PQsendQuery( raw, "SELECT 1 / 0" ) == 1 );
      };
      c.set_log_handler( logger );
      auto attempt = c.transaction_start();
      expect< division_by_zero >( [ & ] { complete_transaction_attempt( attempt ); } );
      inactive( attempt );
      TEST_ASSERT( !c.is_open() );
      c.reset_log_handler();
   }

   void check_failure( connection& c )
   {
      const auto tr = c.transaction();
      TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
      expect< commit_rolled_back >( [ & ] { complete_transaction_attempt( tr->commit_start() ); } );
      TEST_ASSERT( c.is_idle() );
      const auto next = c.transaction();
      auto attempt = next->commit_start();
      c.close();
      try {
         (void)attempt.poll();
         TEST_FAILED;
      }
      catch( const transaction_outcome_unknown& e ) {
         expect< connection_error >( [ & ] { std::rethrow_if_nested( e ); } );
      }
      inactive( attempt );
      TEST_ASSERT( !next->connection() );
      expect< connection_error >( [ & ] { return c.transaction_start(); } );
   }

   void check_lifetime( connection_pool& pool )
   {
      auto attempt = pool.connection()->transaction_start();
      TEST_ASSERT( pool.size() == 0 );
      auto tr = complete_transaction_attempt( attempt );
      TEST_ASSERT( pool.size() == 0 );
      auto finish = tr->rollback_start();
      tr.reset();
      TEST_ASSERT( complete_transaction_attempt( finish ) && pool.size() == 1 );
      const auto c = pool.connection();
      {
         auto abandoned = c->transaction_start();
         abandoned = pool.connection()->transaction_start();
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( pool.size() == 0 );
      const auto other = pool.connection();
      bool unknown = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.commit_outcome_unknown = [ & ]( const auto& ) { unknown = true; };
      other->set_log_handler( logger );
      forbid_wait( *other );
      (void)complete_transaction_attempt( other->transaction_start() )->commit_start();
      TEST_ASSERT( unknown && !other->is_open() );
   }

   void check_callback( connection& c )
   {
      forbid_wait( c );
      std::optional< transaction_attempt > attempt( c.transaction_start() );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.is_busy.before = [ & ]( const auto& ) {
         if( attempt ) {
            expect( [ & ] { return attempt->poll(); } );
            attempt.reset();
         }
      };
      c.set_log_handler( logger );
      const auto tr = attempt->poll();
      TEST_ASSERT( !attempt );
      if( tr ) {
         TEST_ASSERT( complete_transaction_attempt( tr->rollback_start() ) );
      }
      else {
         TEST_ASSERT( !c.is_open() );
      }
      c.reset_log_handler();
   }

   void check_confirmation( connection& c, connection& other, const bool abandon )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(794212, 1)" );
      const auto tr = c.transaction();
      forbid_wait( c );
      bool confirmed = false;
      bool cleanup = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.commit_cleanup_failed = [ & ]( const auto& ) { cleanup = true; };
      logger->transaction.commit_outcome_unknown = []( const auto& ) { TEST_FAILED; };
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* r ) {
         if( r && !confirmed ) {
            // Replace the separator with a response that cannot complete yet.
            auto* raw = c.underlying_raw_ptr();
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "SELECT pg_advisory_xact_lock(794212, 1)" ) == 1 );
            confirmed = true;
         }
      };
      c.set_log_handler( logger );
      {
         auto attempt = tr->commit_start();
         const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
         while( !confirmed ) {
            TEST_ASSERT( !attempt.poll() );
            if( !confirmed ) {
               TEST_ASSERT( PQsocketPoll( attempt.socket(), true, attempt.wait_for_write(), deadline ) == 1 );
            }
         }
         if( !abandon ) {
            c.close();
            TEST_ASSERT( attempt.poll() );
         }
      }
      TEST_ASSERT( cleanup && !tr->connection() && !c.is_open() );
      c.reset_log_handler();
      blocker->rollback();
   }

   void check_savepoint_failure( connection& c )
   {
      const auto parent = c.transaction();
      const auto child = parent->subtransaction();
      bool released = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* r ) {
         if( !r && !released ) {
            // Remove the target after ROLLBACK TO so the subsequent RELEASE fails.
            PQclear( PQexec( c.underlying_raw_ptr(), R"(RELEASE SAVEPOINT "TAOPQ_1")" ) );
            released = true;
         }
      };
      c.set_log_handler( logger );
      forbid_wait( c );
      auto attempt = child->rollback_start();
      expect< sql_error >( [ & ] { complete_transaction_attempt( attempt ); } );
      inactive( attempt );
      TEST_ASSERT( released && !c.is_open() && !child->connection() && parent->connection() );
      c.reset_log_handler();
   }

   void check_abandonment( const std::string& info )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1 } );
      for( const bool pending : { false, true } ) {
         std::string events;
         auto c = pool->connection();
         const std::weak_ptr weak = c;
         auto logger = std::make_shared< tao::pq::log >();
         logger->connection.invalidated = [ & ]( const connection& closed ) {
            TEST_ASSERT( !closed.is_open() );
            events += 'I';
            c->reset_log_handler();
            c.reset();
         };
         logger->transaction.abandoned = [ & ]( const transaction& tr ) {
            TEST_ASSERT( tr.connection() == weak.lock() && !tr.connection()->is_open() );
            TEST_ASSERT( pool->attached() == 1 );
            expect( [ & ] { tr.connection()->close(); } );
            events += 'A';
            throw std::runtime_error( "ignored logging failure" );
         };
         logger->transaction.destructor_rollback_failed = []( const auto& ) { TEST_FAILED; };
         logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
         expect< std::domain_error >( [ & ] {
            const auto tr = complete_transaction_attempt( c->transaction_start() );
            if( pending ) {
               tr->send( "SELECT 42" );
            }
            else {
               expect< division_by_zero >( [ & ] { tr->execute( "SELECT 1 / 0" ); } );
            }
            forbid_wait( *c );
            c->set_log_handler( std::move( logger ) );
            throw std::domain_error( "unwind" );
         } );
         TEST_ASSERT( events == "IA" && weak.expired() );
         TEST_ASSERT( pool->statistics().total() == 0 );
      }
      TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_child_abandonment( connection& c, const bool direct )
   {
      const auto parent = direct ? c.direct() : c.transaction();
      forbid_wait( c );
      auto child = complete_transaction_attempt( parent->subtransaction_start() );
      const auto logger = std::make_shared< tao::pq::log >();
      int abandoned = 0;
      logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
      c.set_log_handler( logger );
      child.reset();
      TEST_ASSERT( abandoned == 1 && !c.is_open() );
      expect< connection_error >( [ & ] { parent->execute( "SELECT 1" ); } );
      c.reset_log_handler();
   }

   void check_explicit_finish( connection& c )
   {
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.abandoned = []( const auto& ) { TEST_FAILED; };
      c.set_log_handler( logger );
      c.transaction().reset();
      TEST_ASSERT( c.is_idle() );
      const auto parent = complete_transaction_attempt( c.transaction_start() );
      {
         const auto child = parent->subtransaction();
         expect< division_by_zero >( [ & ] { child->execute( "SELECT 1 / 0" ); } );
      }
      // The synchronous savepoint rolled back despite its parent's policy.
      TEST_ASSERT( parent->execute( "SELECT 42" ).as< int >() == 42 );
      parent->commit();
      complete_transaction_attempt( c.transaction_start() )->rollback();
      TEST_ASSERT( c.is_idle() );
      forbid_wait( c );
      const auto next = complete_transaction_attempt( c.transaction_start() );
      TEST_ASSERT( complete_transaction_attempt( next->commit_start() ) );
      TEST_ASSERT( c.is_idle() );
      c.reset_log_handler();
   }

   void check_parent_release( connection& c, const bool synchronous )
   {
      auto parent = synchronous ? c.transaction() : complete_transaction_attempt( c.transaction_start() );
      forbid_wait( c );
      const auto child = complete_transaction_attempt( parent->subtransaction_start() );
      const auto logger = std::make_shared< tao::pq::log >();
      int abandoned = 0;
      logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
      c.set_log_handler( logger );
      parent.reset();
      TEST_ASSERT( complete_transaction_attempt( child->rollback_start() ) );
      TEST_ASSERT( abandoned == 1 && !c.is_open() );
      c.reset_log_handler();
   }

   void run()
   {
      const auto info = internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      check_control( *connection::create( info ) );
      check_direct( *connection::create( info ) );
      for( const bool rejection : { false, true } ) {
         for( const bool extra : { false, true } ) {
            check_commit( *connection::create( info ), rejection, extra );
         }
      }
      check_start_failure( *connection::create( info ) );
      check_failure( *connection::create( info ) );
      check_abandonment( info );
      check_explicit_finish( *connection::create( info ) );
      check_child_abandonment( *connection::create( info ), false );
      check_child_abandonment( *connection::create( info ), true );
      check_parent_release( *connection::create( info ), false );
      check_parent_release( *connection::create( info ), true );
      check_savepoint_failure( *connection::create( info ) );
      for( const bool abandon : { false, true } ) {
         check_confirmation( *connection::create( info ), *connection::create( info ), abandon );
      }
      check_lifetime( *connection_pool::create( info ) );
      check_callback( *connection::create( info ) );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
