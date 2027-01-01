// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../../example/event_loop/transaction.hpp"
#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;
   using internal::expect;

   static_assert( internal::valid_attempt< transaction_attempt > );
   static_assert( internal::valid_attempt< transaction_finish_attempt > );

   void inactive( auto& attempt )
   {
      expect( [ & ] { return attempt.poll(); } );
      expect( [ & ] { return attempt.interest(); } );
   }

   void forbid_wait( connection& c )
   {
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
   }

   void check_control( connection& c )
   {
      c.execute( "BEGIN" );
      expect( [ & ] { return c.transaction_start(); } );
      c.execute( "ROLLBACK" );
      const auto direct_pipeline = c.pipeline();
      expect( [ & ] { return c.transaction_start(); } );
      direct_pipeline->finish();
      c.retry_transaction( []( const std::shared_ptr< transaction >& tr ) {
         expect( [ & ] { return tr->commit_start(); } );
         expect( [ & ] { return tr->rollback_start(); } );
      } );

      auto start = c.transaction_start( { .isolation = isolation_level::serializable, .access = access_mode::read_only, .deferrable = true } );
      TEST_ASSERT( ( start.interest().socket == c.socket() ) && start.interest().read );
      expect( [ & ] { return c.direct(); } );
      expect( [ & ] { return c.transaction_start(); } );
      expect( [ & ] { return c.try_flush(); } );
      expect( [ & ] { return c.is_busy(); } );
      expect( [ & ] { c.consume_input(); } );
      expect( [ & ] { return c.pipeline(); } );
      expect( [ & ] { return c.prepare( "p", "SELECT 1" ); } );
      auto moved = std::move( start );
      inactive( start );
      const auto tr = complete_attempt( moved );
      inactive( moved );
      TEST_ASSERT( tr->execute( "SHOW transaction_isolation" ).as< std::string >() == "serializable" );
      TEST_ASSERT( tr->execute( "SHOW transaction_read_only" ).as< std::string >() == "on" );
      TEST_ASSERT( tr->execute( "SHOW transaction_deferrable" ).as< std::string >() == "on" );
      const auto pl = tr->pipeline();
      expect( [ & ] { return tr->commit_start(); } );
      expect( [ & ] { return tr->rollback_start(); } );
      pl->finish();

      auto child_start = tr->subtransaction_start();
      expect( [ & ] { tr->rollback(); } );
      const auto child = complete_attempt( child_start );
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
      TEST_ASSERT( complete_attempt( finish ) );
      inactive( finish );
      TEST_ASSERT( !child->connection() );

      const auto aborted = complete_attempt( tr->subtransaction_start() );
      expect< division_by_zero >( [ & ] { aborted->execute( "SELECT 1 / 0" ); } );
      expect( [ & ] { return aborted->commit_start(); } );
      TEST_ASSERT( complete_attempt( aborted->rollback_start() ) );
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
      forbid_wait( c );
      TEST_ASSERT( complete_attempt( tr->commit_start() ) );
      TEST_ASSERT( c.is_idle() );
      TEST_ASSERT( !tr->connection() );
      const auto parent = complete_attempt( c.transaction_start( { .isolation = isolation_level::read_committed } ) );
      const auto nested = complete_attempt( parent->subtransaction_start() );
      nested->send( "SELECT 1 / 0" );
      TEST_ASSERT( complete_attempt( nested->rollback_start() ) );
      parent->send( "SELECT generate_series(1,1000)" );
      parent->set_chunk_mode( { .rows_per_chunk = 10 } );
      expect( [ & ] { return parent->commit_start(); } );
      TEST_ASSERT( complete_attempt( parent->rollback_start() ) );
      TEST_ASSERT( c.is_idle() );
   }

   void check_restart_after_savepoint( connection& c )
   {
      forbid_wait( c );
      complete_attempt( c.execute_start( "CREATE TEMP TABLE restart_rows (id integer)" ) );
      constexpr auto rows = "SELECT id FROM restart_rows";
      constexpr auto fail = "DO $$ BEGIN RAISE EXCEPTION 'conflict' USING ERRCODE = '40001'; END $$";

      const auto parent = complete_attempt( c.transaction_start() );
      complete_attempt( parent->execute_start( "INSERT INTO restart_rows VALUES (1)" ) );
      const auto child = complete_attempt( parent->subtransaction_start() );
      complete_attempt( child->execute_start( "INSERT INTO restart_rows VALUES (2)" ) );
      expect< serialization_failure >( [ & ] {
         complete_attempt( child->execute_start( fail ) );
      } );

      // Recover command access through the parent, then restart the entire transaction.
      complete_attempt( child->rollback_start() );
      TEST_ASSERT( complete_attempt( parent->execute_start( rows ) ).as< int >() == 1 );
      complete_attempt( parent->rollback_start() );
      TEST_ASSERT( c.is_idle() );

      const auto next = complete_attempt( c.transaction_start() );
      TEST_ASSERT( complete_attempt( next->execute_start( rows ) ).empty() );
      complete_attempt( next->execute_start( "INSERT INTO restart_rows VALUES (3)" ) );
      complete_attempt( next->commit_start() );
      TEST_ASSERT( c.is_idle() );
      TEST_ASSERT( complete_attempt( c.execute_start( rows ) ).as< int >() == 3 );
   }

   void check_direct( connection& c )
   {
      const auto direct = c.direct();
      direct->send( "SELECT 1" );
      expect( [ & ] { return direct->rollback_start(); } );
      expect( [ & ] { return direct->commit_start(); } );
      TEST_ASSERT( direct->get_result().as< int >() == 1 );
      forbid_wait( c );
      const auto tr = complete_attempt( direct->subtransaction_start() );
      TEST_ASSERT( c.transaction_status() == transaction_status::in_transaction );
      TEST_ASSERT( complete_attempt( tr->commit_start() ) );
      auto local = direct->rollback_start();
      // A local finish reserves the protocol until the first poll, even when idle.
      TEST_ASSERT( c.is_idle() );
      expect( [ & ] { return c.try_flush(); } );
      expect( [ & ] { return c.prepare_start( "busy", "SELECT 1" ); } );
      TEST_ASSERT( local.poll() );
      inactive( local );
      TEST_ASSERT( c.try_flush() );
      auto commit = c.direct()->commit_start();
      TEST_ASSERT( commit.poll() );
      const auto copy = complete_attempt( c.transaction_start() );
      copy->send( "COPY (SELECT 1) TO STDOUT" );
      expect( [ & ] { complete_attempt( copy->rollback_start() ); } );
      TEST_ASSERT( !c.is_open() );
   }

   void check_commit( connection& c, const bool rejection, const bool extra, const bool with_parent )
   {
      c.execute( "CREATE TEMP TABLE deferred_test (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      const auto direct = with_parent ? c.direct() : nullptr;
      const auto tr = complete_attempt( direct ? direct->subtransaction_start() : c.transaction_start() );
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
         TEST_ASSERT( complete_attempt( attempt ) && !rejection );
      }
      catch( const unique_violation& e ) {
         TEST_ASSERT( rejection && ( e.sqlstate == "23505" ) && ( e.diagnostics.table_name == "deferred_test" ) );
      }
      inactive( attempt );
      TEST_ASSERT( !tr->connection() && ( cleanup == extra ) && ( c.is_idle() == !extra ) );
      if( direct ) {
         auto commit = direct->commit_start();
         TEST_ASSERT( commit.poll() );
      }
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
      expect< division_by_zero >( [ & ] { complete_attempt( attempt ); } );
      inactive( attempt );
      TEST_ASSERT( !c.is_open() );
      c.reset_log_handler();
   }

   void check_failure( connection& c )
   {
      auto tr = c.transaction();
      expect< division_by_zero >( [ & ] { tr->execute( "SELECT 1 / 0" ); } );
      const std::weak_ptr owner = tr;
      auto pending = tr->commit_start();
      bool reported = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.commit_rolled_back = [ & ]( const auto& current ) {
         expect( [ & ] { return pending.poll(); } );
         reported = true;
         TEST_ASSERT( !owner.expired() && ( current.connection().get() == &c ) );
      };
      c.set_log_handler( logger );
      tr.reset();
      expect< commit_rolled_back >( [ & ] { complete_attempt( pending ); } );
      inactive( pending );
      TEST_ASSERT( reported && owner.expired() && c.is_idle() );
      c.reset_log_handler();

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
      TEST_ASSERT( pool.statistics().idle == 0 );
      auto tr = complete_attempt( attempt );
      TEST_ASSERT( pool.statistics().idle == 0 );
      auto finish = tr->rollback_start();
      const std::weak_ptr owner = tr;
      tr.reset();
      TEST_ASSERT( !owner.expired() );
      TEST_ASSERT( complete_attempt( finish ) && ( pool.statistics().idle == 1 ) );
      TEST_ASSERT( owner.expired() );
      inactive( attempt );
      inactive( finish );

      // Even a local finish owns the checkout until its first poll.
      auto local = pool.connection()->direct()->commit_start();
      TEST_ASSERT( pool.statistics().borrowed == 1 );
      TEST_ASSERT( local.poll() );
      const auto stats = pool.statistics();
      TEST_ASSERT( ( stats.borrowed == 0 ) && ( stats.idle == 1 ) );
      inactive( local );
      const auto c = pool.connection();
      {
         auto abandoned = c->transaction_start();
         abandoned = pool.connection()->transaction_start();
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( pool.statistics().idle == 0 );
      const auto other = pool.connection();
      bool unknown = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.commit_outcome_unknown = [ & ]( const auto& ) { unknown = true; };
      other->set_log_handler( logger );
      forbid_wait( *other );
      (void)complete_attempt( other->transaction_start() )->commit_start();
      TEST_ASSERT( unknown && !other->is_open() );
   }

   void check_callback( connection& c )
   {
      forbid_wait( c );
      auto attempt = c.transaction_start();
      bool checked = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.is_busy.before = [ & ]( const auto& ) {
         expect( [ & ] { return attempt.poll(); } );
         checked = true;
      };
      c.set_log_handler( logger );
      const auto tr = complete_attempt( attempt );
      c.reset_log_handler();
      TEST_ASSERT( checked );
      inactive( attempt );
      TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
   }

   void check_deadlines( connection& c )
   {
      const auto now = PQgetCurrentTimeUSec();
      TEST_ASSERT( expired( now ) );
      expect< std::runtime_error >( [ & ] { check_deadline( now ); } );
      auto local = c.direct()->commit_start();
      expect< std::runtime_error >( [ & ] { return complete( local, now ); } );
      TEST_ASSERT( local.poll() );  // The expired helper never consumed this ready attempt.

      const auto tr = c.transaction();
      forbid_wait( c );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      c.set_log_handler( logger );
      try {
         commit( *tr, now );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         rollback_after_error( *tr, now );
         TEST_ASSERT( std::string( e.what() ) == "deadline expired" );
      }
      TEST_ASSERT( !c.is_open() );
   }

   enum class confirmation
   {
      abandon,
      success,
      rejection
   };

   void check_confirmation( connection& c, connection& other, const confirmation outcome )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(794212, 1)" );
      const auto tr = c.transaction();
      if( outcome == confirmation::rejection ) {
         tr->execute( "CREATE TEMP TABLE rejected (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
         tr->execute( "INSERT INTO rejected VALUES (1), (1)" );
      }
      forbid_wait( c );
      bool confirmed = false;
      int cleanup = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.commit_cleanup_failed = [ & ]( const auto& ) { ++cleanup; };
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
               internal::wait_for_interest( attempt.interest(), deadline );
            }
         }
         TEST_ASSERT( attempt.interest().read && !attempt.interest().write );
         if( outcome == confirmation::rejection ) {
            expect< unique_violation >( [ & ] { finish( c, std::move( attempt ), PQgetCurrentTimeUSec() ); } );
         }
         else if( outcome == confirmation::success ) {
            finish( c, std::move( attempt ), PQgetCurrentTimeUSec() );
         }
      }
      TEST_ASSERT( ( cleanup == 1 ) && !tr->connection() && !c.is_open() );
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
      expect< sql_error >( [ & ] { complete_attempt( attempt ); } );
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
         const std::weak_ptr installed = logger;
         logger->connection.invalidated = [ & ]( const connection& closed ) {
            TEST_ASSERT( !closed.is_open() );
            events += 'I';
            c.reset();
         };
         logger->transaction.abandoned = [ & ]( const transaction& tr ) {
            TEST_ASSERT( installed.use_count() == 1 );
            TEST_ASSERT( ( tr.connection() == weak.lock() ) && !tr.connection()->is_open() );
            TEST_ASSERT( pool->statistics().borrowed == 1 );
            expect( [ & ] { tr.connection()->close(); } );
            events += 'A';
            throw std::runtime_error( "ignored logging failure" );
         };
         logger->transaction.destructor_rollback_failed = []( const auto& ) { TEST_FAILED; };
         logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
         expect< std::domain_error >( [ & ] {
            const auto tr = complete_attempt( c->transaction_start() );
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
         TEST_ASSERT( ( events == "IA" ) && weak.expired() );
         TEST_ASSERT( pool->statistics().total() == 0 );
      }
      TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_child_abandonment( connection& c, const bool direct )
   {
      const auto parent = direct ? c.direct() : c.transaction();
      forbid_wait( c );
      auto child = complete_attempt( parent->subtransaction_start() );
      const auto logger = std::make_shared< tao::pq::log >();
      int abandoned = 0;
      logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
      c.set_log_handler( logger );
      child.reset();
      TEST_ASSERT( ( abandoned == 1 ) && !c.is_open() );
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
      const auto parent = complete_attempt( c.transaction_start() );
      {
         const auto child = parent->subtransaction();
         expect< division_by_zero >( [ & ] { child->execute( "SELECT 1 / 0" ); } );
      }
      // The synchronous savepoint rolled back despite its parent's policy.
      TEST_ASSERT( parent->execute( "SELECT 42" ).as< int >() == 42 );
      parent->commit();
      complete_attempt( c.transaction_start() )->rollback();
      TEST_ASSERT( c.is_idle() );
      forbid_wait( c );
      const auto next = complete_attempt( c.transaction_start() );
      TEST_ASSERT( complete_attempt( next->commit_start() ) );
      TEST_ASSERT( c.is_idle() );
      c.reset_log_handler();
   }

   void check_parent_release( connection& c, const bool synchronous_parent, const bool synchronous_child )
   {
      auto parent = synchronous_parent ? c.transaction() : complete_attempt( c.transaction_start() );
      const auto child = synchronous_child ? parent->subtransaction() : complete_attempt( parent->subtransaction_start() );
      forbid_wait( c );
      const auto logger = std::make_shared< tao::pq::log >();
      int abandoned = 0;
      logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
      c.set_log_handler( logger );
      parent.reset();
      TEST_ASSERT( complete_attempt( child->rollback_start() ) );
      TEST_ASSERT( ( abandoned == 1 ) && !c.is_open() );
      c.reset_log_handler();
   }

   void run()
   {
      const auto info = internal::test_database();
      check_control( *connection::create( info ) );
      check_restart_after_savepoint( *connection::create( info ) );
      check_direct( *connection::create( info ) );
      for( const bool rejection : { false, true } ) {
         for( const bool extra : { false, true } ) {
            check_commit( *connection::create( info ), rejection, extra, false );
            check_commit( *connection::create( info ), rejection, extra, true );
         }
      }
      check_start_failure( *connection::create( info ) );
      check_failure( *connection::create( info ) );
      check_deadlines( *connection::create( info ) );
      {
         const auto c = connection::create( info );
         const auto tr = c->transaction();
         forbid_wait( *c );
         auto attempt = tr->commit_start();
         expect< transaction_outcome_unknown >( [ & ] { finish( *c, std::move( attempt ), PQgetCurrentTimeUSec() ); } );
         TEST_ASSERT( !c->is_open() && !tr->connection() );
      }
      check_abandonment( info );
      check_explicit_finish( *connection::create( info ) );
      check_child_abandonment( *connection::create( info ), false );
      check_child_abandonment( *connection::create( info ), true );
      for( const bool synchronous_parent : { false, true } ) {
         check_parent_release( *connection::create( info ), synchronous_parent, false );
         check_parent_release( *connection::create( info ), synchronous_parent, true );
      }
      check_savepoint_failure( *connection::create( info ) );
      for( const auto outcome : { confirmation::abandon, confirmation::success, confirmation::rejection } ) {
         check_confirmation( *connection::create( info ), *connection::create( info ), outcome );
      }
      check_lifetime( *connection_pool::create( info ) );
      check_callback( *connection::create( info ) );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
