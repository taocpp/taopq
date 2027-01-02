// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>
#include <tao/pq/internal/demangle.hpp>
#include <tao/pq/task.hpp>

namespace
{
   using namespace tao::pq;
   using namespace std::chrono_literals;
   using internal::expect;
   using std::chrono::steady_clock;
   using time_point = steady_clock::time_point;
   constexpr auto expired = time_point::min();
   using handle = std::shared_ptr< transaction >;

   template< typename Source, typename F >
   concept accepted = requires( Source& source, F f ) {
      source.retry_transaction( f );
   };

   struct throwing_move
   {
      throwing_move( const throwing_move& ) = delete;
      throwing_move( throwing_move&& ) noexcept( false );
      void operator=( const throwing_move& ) = delete;
      void operator=( throwing_move&& ) = delete;
      ~throwing_move() = default;
   };

   template< typename Source >
   consteval auto check_retry_callbacks() -> bool
   {
      static_assert( accepted< Source, void( const handle& ) > );
      static_assert( accepted< Source, int( const handle& ) > );
      static_assert( accepted< Source, result( const handle& ) > );
      static_assert( accepted< Source, parameter( const handle& ) > );
      static_assert( accepted< Source, std::unique_ptr< int >( handle ) > );
      static_assert( !accepted< Source, void() > );
      static_assert( !accepted< Source, void( handle& ) > );
      static_assert( !accepted< Source, int&( const handle& ) > );
      static_assert( !accepted< Source, int&&( const handle& ) > );
      static_assert( !accepted< Source, throwing_move( const handle& ) > );
      static_assert( !accepted< Source, task< void >( const handle& ) > );
      static_assert( !accepted< Source, task< int >( const handle& ) > );
      return true;
   }

   static_assert( check_retry_callbacks< connection >() );
   static_assert( check_retry_callbacks< connection_pool >() );

   constexpr auto fail = "DO $$ BEGIN RAISE EXCEPTION 'conflict' USING ERRCODE = '40001', DETAIL = 'retry test'; END $$";

   // Separate captured counters from state checks after exception unwinding on clang-cl.
   void check_count( const std::string_view name, const auto actual, const auto expected, const std::source_location location = std::source_location::current() )
   {
      std::cerr << location.function_name() << " at line " << location.line() << ": " << name << ' ' << actual << ", expected " << expected << '\n';
      if( !std::cmp_equal( actual, expected ) ) {
         TEST_FAILED;
      }
   }

   void report_pool( const connection_pool& pool )
   {
      const auto stats = pool.statistics();
      std::cerr << "Pool idle " << stats.idle << ", borrowed " << stats.borrowed << ", creating " << stats.creating << ", processing " << stats.processing << '\n';
   }

   void report_attempts( const connection& c, const int attempts )
   {
      std::cerr << "Attempts " << attempts << ", connection " << taopq_format_as( c.status() )
                << ", transaction " << taopq_format_as( c.transaction_status() ) << '\n';
   }

   void check_options( connection& c )
   {
      const auto pid = c.backend_pid();
      std::size_t attempts = 0;
      std::size_t retries = 0;
      constexpr transaction_options settings{ .isolation = isolation_level::serializable, .access = access_mode::read_only, .deferrable = true };
      const auto value = c.retry_transaction(
         [ &, counter = std::make_unique< int >( 0 ) ]( const handle& tr ) mutable {
            ++attempts;
            tr->require_database_transaction();
            ++*counter;
            TEST_ASSERT( tr->connection()->backend_pid() == pid );
            TEST_ASSERT( tr->execute( "SHOW transaction_isolation" ).as< std::string >() == "serializable" );
            TEST_ASSERT( tr->execute( "SHOW transaction_read_only" ).as< std::string >() == "on" );
            TEST_ASSERT( tr->execute( "SHOW transaction_deferrable" ).as< std::string >() == "on" );
            if( attempts == 1 ) {
               tr->execute( fail );
            }
            if( attempts == 2 ) {
               tr->execute( "DO $$ BEGIN RAISE EXCEPTION 'deadlock' USING ERRCODE = '40P01'; END $$" );
            }
            return std::move( counter );
         },
         { .transaction = settings,
           .on_retry = [ & ]( std::size_t attempt, const sql_error& e ) {
              ++retries;
              check_count( "attempts", attempts, attempt );
              check_count( "retries", retries, attempt );
              TEST_ASSERT( c.is_idle() );
              TEST_ASSERT( e.sqlstate == ( ( attempt == 1 ) ? "40001" : "40P01" ) );
           } } );
      check_count( "work counter", *value, 3 );
      check_count( "attempts", attempts, 3 );
      check_count( "retries", retries, 2 );

      const auto params = c.retry_transaction( []( const handle& tr ) {
         return parameter( tr->execute( "SELECT 42" ).as< int >() );
      } );
      TEST_ASSERT( c.execute( "SELECT $1::int", params ).as< int >() == 42 );

      // Keeping a finished child must not keep the managed transaction alive.
      handle child;
      attempts = 0;
      c.retry_transaction( [ & ]( const handle& tr ) {
         child = tr->subtransaction();
         child->commit();
         TEST_ASSERT( !child->connection() && ( tr.use_count() == 1 ) );
         if( ++attempts == 1 ) {
            tr->execute( fail );
         }
      } );
      check_count( "attempts", attempts, 2 );
      TEST_ASSERT( c.is_idle() );

      // Changing the caller's options cannot alter an active retry loop.
      transaction_retry_options options{ .max_attempts = 2, .on_retry = [ & ]( auto, const auto& ) { ++retries; } };
      attempts = retries = 0;
      c.retry_transaction(
         [ & ]( const handle& tr ) {
            if( ++attempts == 1 ) {
               options = { .max_attempts = 1 };
               tr->execute( fail );
            }
         },
         options );
      check_count( "attempts", attempts, 2 );
      check_count( "retries", retries, 1 );

      for( const std::size_t limit : { 1U, 3U } ) {
         attempts = retries = 0;
         try {
            c.retry_transaction(
               [ & ]( const handle& tr ) {
                  ++attempts;
                  tr->execute( fail );
               },
               { .max_attempts = limit, .on_retry = [ & ]( std::size_t, const sql_error& ) { ++retries; } } );
            TEST_FAILED;
         }
         catch( const serialization_failure& e ) {
            TEST_ASSERT( ( e.sqlstate == "40001" ) && ( e.diagnostics.detail == "retry test" ) );
         }
         check_count( "attempts", attempts, limit );
         check_count( "retries", retries, limit - 1 );
         TEST_ASSERT( c.is_idle() );
      }
   }

   template< typename E >
   void check_once( connection& c, const auto& work, const std::source_location location = std::source_location::current() )
   {
      int attempts = 0;
      std::cerr << "Expecting " << internal::demangle< E >() << " at " << location.file_name() << ':' << location.line() << '\n';
      expect< E >( [ & ] {
         c.retry_transaction(
            [ & ]( const handle& tr ) {
               ++attempts;
               work( tr );
            },
            { .on_retry = []( const std::size_t attempt, const sql_error& e ) {
               std::cerr << "Unexpected retry after attempt " << attempt << " (SQLSTATE " << e.sqlstate << ")\n";
               TEST_FAILED;
            } } );
      },
                   location );
      report_attempts( c, attempts );
      TEST_ASSERT( attempts == 1 );
      TEST_ASSERT( c.is_idle() );
   }

   void check_failures( connection& c, connection& other )
   {
      check_once< statement_completion_unknown >( c, []( const handle& tr ) { tr->execute( "DO $$ BEGIN RAISE EXCEPTION 'unknown' USING ERRCODE = '40003'; END $$" ); } );
      check_once< unique_violation >( c, []( const handle& tr ) { tr->execute( "DO $$ BEGIN RAISE EXCEPTION 'duplicate' USING ERRCODE = '23505'; END $$" ); } );
      check_once< query_canceled >( c, []( const handle& tr ) { tr->execute( "DO $$ BEGIN RAISE EXCEPTION 'cancelled' USING ERRCODE = '57014'; END $$" ); } );
      check_once< serialization_failure >( c, [ & ]( const handle& ) { other.execute( fail ); } );
      check_once< int >( c, []( const handle& ) { throw 42; } );
      check_once< commit_rolled_back >( c, []( const handle& tr ) { expect< serialization_failure >( [ & ] { tr->execute( fail ); } ); } );
      check_once< std::logic_error >( c, []( const handle& tr ) { tr->commit(); } );
      check_once< std::logic_error >( c, []( const handle& tr ) { tr->rollback(); } );
      check_once< std::logic_error >( c, []( const handle& tr ) { tr->send( "SELECT 42" ); } );
      handle retained;
      check_once< std::logic_error >( c, [ & ]( const handle& tr ) { retained = tr; } );
      TEST_ASSERT( !retained->connection() );

      // Keeping an extra owner prevents replay even when the parent is failed.
      c.execute( "CREATE TEMP TABLE retained_rows (id integer)" );
      retained.reset();
      check_once< serialization_failure >( c, [ & ]( const handle& tr ) {
         retained = tr;
         tr->execute( "INSERT INTO retained_rows VALUES (1)" );
         tr->execute( fail );
      } );
      TEST_ASSERT( retained && !retained->connection() );
      TEST_ASSERT( c.execute( "SELECT id FROM retained_rows" ).empty() );

      int attempts = 0;
      expect< deadlock_detected >( [ & ] {
         c.retry_transaction(
            [ & ]( const handle& tr ) {
               ++attempts;
               tr->execute( fail );
            },
            { .on_retry = [ & ]( const std::size_t attempt, const sql_error& e ) {
               std::cerr << "Throwing from on_retry after attempt " << attempt << " (SQLSTATE " << e.sqlstate << ")\n";
               report_attempts( c, attempts );
               throw deadlock_detected( "callback failed", "40P01" );
            } } );
      } );
      std::cerr << "Caught deadlock_detected from on_retry\n";
      report_attempts( c, attempts );
      TEST_ASSERT( attempts == 1 );
      TEST_ASSERT( c.is_idle() );
      const auto parent = c.transaction();
      expect< std::logic_error >( [ & ] { c.retry_transaction( []( const handle& ) { TEST_FAILED; } ); } );
      parent->rollback();
   }

   void check_savepoint_recovery( connection& c )
   {
      c.execute( "CREATE TEMP TABLE retry_rows (id integer)" );
      constexpr auto rows = "SELECT id FROM retry_rows ORDER BY id";

      const auto start_child = []( const handle& tr ) {
         tr->execute( "INSERT INTO retry_rows VALUES (1)" );
         const auto child = tr->subtransaction();
         child->execute( "INSERT INTO retry_rows VALUES (2)" );
         return child;
      };

      // Both paths restore a healthy parent before the error reaches the helper.
      // The escaping exception still rolls back the parent's earlier insert.
      for( const bool explicit_rollback : { false, true } ) {
         check_once< serialization_failure >( c, [ &start_child, explicit_rollback ]( const handle& tr ) {
            const auto child = start_child( tr );
            try {
               child->execute( fail );
            }
            catch( const serialization_failure& ) {
               if( explicit_rollback ) {
                  child->rollback();
               }
               throw;
            }
         } );
         TEST_ASSERT( c.execute( rows ).empty() );
      }

      {
         int attempts = 0;
         c.retry_transaction(
            [ & ]( const handle& tr ) {
               ++attempts;
               const auto child = start_child( tr );
               expect< serialization_failure >( [ & ] { child->execute( fail ); } );
               child->rollback();
               tr->execute( "INSERT INTO retry_rows VALUES (3)" );
            },
            { .on_retry = []( auto, const auto& ) { TEST_FAILED; } } );
         check_count( "attempts", attempts, 1 );
         TEST_ASSERT( c.is_idle() );
         TEST_ASSERT( c.execute( rows ).as_container< std::vector< int > >() == std::vector< int >{ 1, 3 } );
      }

      // A new error on the parent after recovery can still cause replay.
      c.execute( "TRUNCATE retry_rows" );
      {
         int attempts = 0;
         int retries = 0;
         c.retry_transaction(
            [ & ]( const handle& tr ) {
               ++attempts;
               tr->execute( "INSERT INTO retry_rows VALUES ($1)", attempts );
               if( attempts == 1 ) {
                  const auto child = tr->subtransaction();
                  expect< serialization_failure >( [ & ] { child->execute( fail ); } );
                  child->rollback();
                  tr->execute( fail );
               }
            },
            { .on_retry = [ & ]( auto, const auto& ) { ++retries; } } );
         check_count( "attempts", attempts, 2 );
         check_count( "retries", retries, 1 );
         TEST_ASSERT( c.execute( rows ).as< int >() == 2 );
      }
   }

   void check_savepoint_cleanup_failure( const std::string& info )
   {
      std::exception_ptr cleanup_error;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.destructor_rollback_failed = [ & ]( const auto& ) { cleanup_error = std::current_exception(); };
      const auto c = connection::create( info );
      c->set_log_handler( logger );

      int attempts = 0;
      expect< serialization_failure >( [ & ] {
         c->retry_transaction(
            [ & ]( const handle& tr ) {
               ++attempts;
               const auto child = tr->subtransaction();
               try {
                  child->execute( fail );
               }
               catch( const serialization_failure& ) {
                  // Expire only the child's automatic rollback during unwinding.
                  c->set_deadline( expired );
                  throw;
               }
            },
            { .on_retry = []( auto, const auto& ) { TEST_FAILED; } } );
      } );
      check_count( "attempts", attempts, 1 );
      TEST_ASSERT( !c->is_open() && cleanup_error );
      expect< timeout_reached >( [ & ] { std::rethrow_exception( cleanup_error ); } );
   }

   void check_exception_propagation( connection& c )
   {
      // The same server error leaves the parent failed in both cases.
      int attempts = 0;
      int retries = 0;
      c.retry_transaction(
         [ & ]( const handle& tr ) {
            if( ++attempts == 1 ) {
               try {
                  tr->execute( fail );
               }
               catch( const serialization_failure& ) {
                  throw;
               }
            }
         },
         { .on_retry = [ & ]( auto, const auto& ) { ++retries; } } );
      check_count( "attempts", attempts, 2 );
      check_count( "retries", retries, 1 );

      struct translated_conflict
      {};
      check_once< translated_conflict >( c, []( const handle& tr ) {
         try {
            tr->execute( fail );
         }
         catch( const serialization_failure& ) {
            throw translated_conflict{};
         }
      } );
   }

   void check_conflict( connection& c, connection& other )
   {
      // The competitor commits between the snapshot read and the first update.
      c.execute( "DROP TABLE IF EXISTS tao_retry_test" );
      c.execute( "CREATE TABLE tao_retry_test (n INTEGER)" );
      c.execute( "INSERT INTO tao_retry_test VALUES (1)" );
      int attempts = 0;
      const auto r = c.retry_transaction(
         [ & ]( const handle& tr ) {
            ++attempts;
            const auto n = tr->execute( "SELECT n FROM tao_retry_test" ).as< int >();
            if( attempts == 1 ) {
               TEST_ASSERT( n == 1 );
               other.execute( "UPDATE tao_retry_test SET n = 20" );
            }
            return tr->execute( "UPDATE tao_retry_test SET n = $1 RETURNING n", n + 1 );
         },
         { .transaction = { .isolation = isolation_level::serializable } } );
      check_count( "attempts", attempts, 2 );
      TEST_ASSERT( r.as< int >() == 21 );
      TEST_ASSERT( other.execute( "SELECT n FROM tao_retry_test" ).as< int >() == 21 );
      c.execute( "DROP TABLE tao_retry_test" );
   }

   void check_shift_example( const std::shared_ptr< connection >& conn )
   {
      conn->execute( "CREATE TEMP TABLE on_call (shift_id integer, member_id integer, PRIMARY KEY (shift_id, member_id))" );
      conn->execute( "INSERT INTO on_call (shift_id, member_id) VALUES ($1, $2), ($1, $3)", 7, 42, 43 );

      using tr_ptr = std::shared_ptr< tao::pq::transaction >;

      const auto leave_shift =
         [ shift = 7, member = 42 ]( const tr_ptr& tr ) {
            const auto count = tr->execute(
               "SELECT count(*) FROM on_call "
               "WHERE shift_id = $1",
               shift );
            if( count.as< long long >() < 2 ) {
               return false;
            }

            const auto deletion = tr->execute(
               "DELETE FROM on_call "
               "WHERE shift_id = $1 AND member_id = $2",
               shift,
               member );
            return deletion.rows_affected() == 1;
         };

      const bool removed = conn->retry_transaction(
         leave_shift,
         { .transaction = { .isolation = tao::pq::isolation_level::serializable } } );

      TEST_ASSERT( removed );
      TEST_ASSERT( conn->execute( "SELECT member_id FROM on_call" ).as< int >() == 43 );
      conn->execute( "UPDATE on_call SET member_id = $1 WHERE member_id = $2", 42, 43 );
      TEST_ASSERT( !conn->retry_transaction( leave_shift, { .transaction = { .isolation = isolation_level::serializable } } ) );
      TEST_ASSERT( conn->execute( "SELECT member_id FROM on_call" ).as< int >() == 42 );
   }

   void check_pool( const std::string& info )
   {
      int initialized = 0;
      const auto failing = connection_pool::create( info, { .initialize = [ & ]( connection& c ) {
                                                       ++initialized;
                                                       c.execute( fail );
                                                    } } );
      expect< serialization_failure >( [ & ] { failing->retry_transaction( []( const handle& ) { TEST_FAILED; } ); } );
      report_pool( *failing );
      check_count( "initializations", initialized, 1 );
      TEST_ASSERT( failing->statistics().idle == 0 );

      auto pool = connection_pool::create( info, { .max_connections = 1 } );
      expect< std::invalid_argument >( [ & ] { pool->retry_transaction( []( const handle& ) { TEST_FAILED; }, { .max_attempts = 0 } ); } );
      TEST_ASSERT( pool->statistics().total() == 0 );
      {
         const auto checkout = pool->connection();
         checkout->execute( "SET default_transaction_deferrable = on" );
         expect< pool_exhausted >( [ & ] { pool->retry_transaction( []( const handle& ) { TEST_FAILED; } ); } );
      }
      const std::weak_ptr weak = pool;
      std::weak_ptr< connection > checkout;
      int attempts = 0;
      pool->retry_transaction(
         [ & ]( const handle& tr ) {
            TEST_ASSERT( !weak.expired() && checkout.expired() );
            checkout = tr->connection();
            TEST_ASSERT( tr->execute( "SHOW transaction_deferrable" ).as< std::string >() == "off" );
            if( ++attempts == 1 ) {
               pool.reset();
               tr->execute( fail );
            }
            const auto child = tr->subtransaction();
            child->execute( "SELECT 42" );
            child->commit();
         },
         { .transaction = { .deferrable = false },
           .on_retry = [ & ]( auto, const auto& ) {
              TEST_ASSERT( checkout.expired() && ( weak.lock()->statistics().borrowed == 0 ) );
              TEST_ASSERT( weak.lock()->execute( "SELECT 42" ).as< int >() == 42 );
           } } );
      check_count( "attempts", attempts, 2 );
      TEST_ASSERT( weak.expired() && checkout.expired() );
   }

   void check_pool_exhaustion_on_retry( const std::string& info )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1 } );
      std::shared_ptr< connection > checkout;
      int attempts = 0;
      int retries = 0;
      expect< pool_exhausted >( [ & ] {
         pool->retry_transaction(
            [ & ]( const handle& tr ) {
               ++attempts;
               tr->execute( fail );
            },
            { .on_retry = [ & ]( auto, const auto& ) {
               ++retries;
               // Occupy the only slot until the next checkout fails.
               checkout = pool->connection();
            } } );
      } );
      check_count( "attempts", attempts, 1 );
      check_count( "retries", retries, 1 );
      TEST_ASSERT( checkout && ( pool->statistics().borrowed == 1 ) );
      checkout.reset();
      TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_borrowed_retry( const std::string& info )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1 } );
      const auto c = pool->connection();
      c->execute( "CREATE TEMP TABLE borrowed_rows (id integer)" );
      int attempts = 0;
      int retries = 0;
      c->retry_transaction(
         [ & ]( const handle& tr ) {
            ++attempts;
            // The session keeps the table, but rollback removes the first row.
            TEST_ASSERT( tr->execute( "SELECT id FROM borrowed_rows" ).empty() );
            tr->execute( "INSERT INTO borrowed_rows VALUES ($1)", attempts );
            if( attempts == 1 ) {
               tr->execute( fail );
            }
         },
         { .on_retry = [ & ]( auto, const auto& ) {
            ++retries;
            TEST_ASSERT( pool->statistics().borrowed == 1 );
            expect< pool_exhausted >( [ & ] { return pool->connection(); } );
         } } );
      check_count( "attempts", attempts, 2 );
      check_count( "retries", retries, 1 );
      TEST_ASSERT( c->execute( "SELECT id FROM borrowed_rows" ).as< int >() == 2 );
   }

   void reject_commit( const handle& tr )
   {
      tr->execute( "CREATE TEMP TABLE retry_deferred (id integer)" );
      tr->execute( "CREATE FUNCTION pg_temp.reject_retry() RETURNS trigger LANGUAGE plpgsql AS $$ "
                   "BEGIN RAISE EXCEPTION 'commit conflict' USING ERRCODE = '40001'; END $$" );
      tr->execute( "CREATE CONSTRAINT TRIGGER reject_retry AFTER INSERT ON retry_deferred "
                   "DEFERRABLE INITIALLY DEFERRED FOR EACH ROW EXECUTE FUNCTION pg_temp.reject_retry()" );
      tr->execute( "INSERT INTO retry_deferred VALUES (1)" );
   }

   void check_commit( const std::string& info )
   {
      PGconn* pending = nullptr;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* result ) {
         if( result && pending ) {
            // Leave an extra response after the confirmed COMMIT outcome.
            auto* raw = std::exchange( pending, nullptr );
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
         }
      };

      for( const bool cleanup_failure : { false, true } ) {
         const auto pool = connection_pool::create( info, { .max_connections = 1 } );
         pool->set_log_handler( logger );
         int attempts = 0;
         int retries = 0;
         std::weak_ptr< int > provisional;
         const auto value = pool->retry_transaction(
            [ & ]( const handle& tr ) {
               if( ++attempts == 1 ) {
                  reject_commit( tr );
                  if( cleanup_failure ) {
                     pending = tr->connection()->underlying_raw_ptr();
                  }
               }
               auto v = std::make_shared< int >( attempts );
               provisional = v;
               return v;
            },
            { .on_retry = [ & ]( std::size_t n, const sql_error& e ) {
               ++retries;
               TEST_ASSERT( ( n == 1 ) && ( e.sqlstate == "40001" ) && ( e.diagnostics.message_primary == "commit conflict" ) );
               const auto stats = pool->statistics();
               TEST_ASSERT( provisional.expired() && ( stats.borrowed == 0 ) && ( stats.idle == ( cleanup_failure ? 0U : 1U ) ) );
            } } );
         check_count( "retries", retries, 1 );
         check_count( "attempts", attempts, 2 );
         TEST_ASSERT( *value == 2 );

         // A confirmed success survives a subsequent cleanup failure.
         const auto result = pool->retry_transaction( [ & ]( const handle& tr ) {
            pending = tr->connection()->underlying_raw_ptr();
            return 42;
         } );
         TEST_ASSERT( ( result == 42 ) && ( pool->statistics().idle == 0 ) );
      }

      auto c = connection::create( info );
      c->set_log_handler( logger );
      expect< serialization_failure >( [ & ] {
         c->retry_transaction(
            [ & ]( const handle& tr ) {
               reject_commit( tr );
               pending = tr->connection()->underlying_raw_ptr();
            },
            { .on_retry = []( auto, const auto& ) { TEST_FAILED; } } );
      } );
      TEST_ASSERT( !c->is_open() );

      c = connection::create( info );
      int calls = 0;
      c->retry_transaction( [ & ]( const handle& tr ) {
         TEST_ASSERT( tr->connection() == c );
         if( ++calls == 1 ) {
            reject_commit( tr );
         }
      } );
      check_count( "calls", calls, 2 );
      TEST_ASSERT( c->is_idle() );
   }

   void check_interruption( const std::string& info )
   {
      const auto pool = connection_pool::create( info );
      // Even a retryable exception nested in an unknown outcome is never replayed.
      int commits = 0;
      expect< transaction_outcome_unknown >( [ & ] {
         pool->retry_transaction( [ & ]( const handle& tr ) {
            ++commits;
            tr->connection()->set_poll_callback( []( auto, auto ) -> poll::status {
               throw serialization_failure( "poll failure", "40001" );
            } );
         } );
      } );
      report_pool( *pool );
      check_count( "interrupted commits", commits, 1 );
      TEST_ASSERT( pool->statistics().idle == 0 );

      for( const bool commit : { false, true } ) {
         int attempts = 0;
         const auto operation = [ & ] {
            pool->retry_transaction( [ & ]( const handle& tr ) {
               ++attempts;
               tr->connection()->set_poll_callback( []( auto, auto ) { return poll::status::timeout; } );
               if( !commit ) {
                  tr->execute( "SELECT 1" );
               }
            } );
         };
         if( commit ) {
            expect< transaction_outcome_unknown >( operation );
         }
         else {
            expect< timeout_reached >( operation );
         }
         report_pool( *pool );
         check_count( commit ? "commit timeout attempts" : "query timeout attempts", attempts, 1 );
         TEST_ASSERT( pool->statistics().idle == 0 );
      }
      int attempts = 0;
      try {
         pool->retry_transaction( [ & ]( const handle& tr ) {
            ++attempts;
            try {
               tr->execute( fail );
            }
            catch( const serialization_failure& ) {
               tr->connection()->set_poll_callback( []( auto, auto ) { return poll::status::timeout; } );
               throw;
            }
         } );
         TEST_FAILED;
      }
      catch( const rollback_failed& e ) {
         TEST_ASSERT( e.original_exception && e.rollback_exception );
         try {
            std::rethrow_exception( e.original_exception );
         }
         catch( const serialization_failure& cause ) {
            TEST_ASSERT( ( cause.sqlstate == "40001" ) && ( cause.diagnostics.detail == "retry test" ) );
         }
         expect< timeout_reached >( [ & ] { std::rethrow_exception( e.rollback_exception ); } );
      }
      report_pool( *pool );
      check_count( "rollback timeout attempts", attempts, 1 );
      TEST_ASSERT( pool->statistics().total() == 0 );
   }

   void check_application_rollback_failure( const std::string& info )
   {
      struct work_error
      {};
      struct poll_error
      {};

      const auto c = connection::create( info );
      try {
         c->retry_transaction( [ & ]( const handle& ) {
            c->set_poll_callback( []( auto, auto ) -> poll::status { throw poll_error{}; } );
            throw work_error{};
         } );
         TEST_FAILED;
      }
      catch( const rollback_failed& e ) {
         TEST_ASSERT( e.original_exception && e.rollback_exception );
         expect< work_error >( [ & ] { std::rethrow_exception( e.original_exception ); } );
         expect< poll_error >( [ & ] { std::rethrow_exception( e.rollback_exception ); } );
      }
      TEST_ASSERT( !c->is_open() );
   }

   void check_blocked_rollback( const std::string& info )
   {
      const auto c = connection::create( info );
      std::optional< query_attempt > pending;
      try {
         c->retry_transaction( [ & ]( const handle& tr ) {
            pending.emplace( tr->execute_start( "SELECT 1" ) );
            throw std::runtime_error( "work failed" );
         } );
         TEST_FAILED;
      }
      catch( const rollback_failed& e ) {
         TEST_ASSERT( e.original_exception && e.rollback_exception );
         expect< std::runtime_error >( [ & ] { std::rethrow_exception( e.original_exception ); } );
         expect< std::logic_error >( [ & ] { std::rethrow_exception( e.rollback_exception ); } );
      }
      TEST_ASSERT( !c->is_open() );
   }

   void check_deadline_options( connection& c )
   {
      const auto original = steady_clock::now() + 1h;
      c.set_deadline( original );
      c.set_timeout( 1min );
      const auto no_work = []( const handle& ) { TEST_FAILED; };
      expect< timeout_reached >( [ & ] { c.retry_transaction( no_work, { .deadline = expired } ); } );
      TEST_ASSERT( c.is_idle() && ( c.deadline() == original ) );

      for( const auto requested : { original - 30min, time_point::max() } ) {
         const auto limit = ( requested < original ) ? requested : original;
         int calls = 0;
         transaction_retry_options options{
            .on_retry = [ & ]( auto, const auto& ) {
               c.reset_deadline();
               TEST_ASSERT( c.deadline() == limit );
            },
            .deadline = requested
         };
         const auto answer = c.retry_transaction( [ & ]( const handle& tr ) {
            TEST_ASSERT( ( c.deadline() == limit ) && ( c.timeout() == 1min ) );
            options.deadline = expired;
            c.set_deadline( time_point::max() );
            TEST_ASSERT( c.deadline() == limit );
            c.set_deadline( expired );
            expect< timeout_reached >( [ & ] { tr->execute( "SELECT 0" ); } );
            c.reset_deadline();
            TEST_ASSERT( c.deadline() == limit );
            if( ++calls == 1 ) {
               tr->execute( fail );
            }
            return tr->execute( "SELECT 42" ).as< int >();
         },
                                                  options );
         check_count( "calls", calls, 2 );
         TEST_ASSERT( answer == 42 );
         TEST_ASSERT( ( c.deadline() == original ) && ( c.timeout() == 1min ) );
      }

      const auto conflict = []( const handle& tr ) { tr->execute( fail ); };
      const auto limit = original - 30min;
      expect< serialization_failure >( [ & ] { c.retry_transaction( conflict, { .max_attempts = 1, .deadline = limit } ); } );
      TEST_ASSERT( ( c.deadline() == original ) && c.is_idle() );
      expect< int >( [ & ] { c.retry_transaction( conflict, { .on_retry = []( auto, const auto& ) { throw 42; }, .deadline = limit } ); } );
      TEST_ASSERT( ( c.deadline() == original ) && c.is_idle() );
      expect< int >( [ & ] { c.retry_transaction( []( const handle& ) { throw 42; }, { .deadline = limit } ); } );
      TEST_ASSERT( ( c.deadline() == original ) && c.is_idle() );

      // An earlier connection deadline also bounds the retry callback.
      const auto early = steady_clock::now() + 150ms;
      c.set_deadline( early );
      int callbacks = 0;
      expect< timeout_reached >( [ & ] {
         c.retry_transaction(
            conflict,
            { .on_retry = [ & ]( auto, const auto& ) {
                ++callbacks;
                c.set_deadline( original );
                TEST_ASSERT( c.deadline() == early );
                std::this_thread::sleep_until( early );
             },
              .deadline = original } );
      } );
      check_count( "callbacks", callbacks, 1 );
      TEST_ASSERT( c.is_idle() && ( c.deadline() == early ) );
      c.set_deadline( original );

      // Without a retry budget, the caller retains control of the connection setting.
      c.retry_transaction( [ & ]( const handle& ) { c.reset_deadline(); } );
      TEST_ASSERT( !c.deadline() );
      c.reset_timeout();
   }

   void check_pool_deadline( const std::string& info )
   {
      int initialized = 0;
      const auto limit = steady_clock::now() + 1min;
      const auto pool = connection_pool::create( info, { .initialize = [ & ]( connection& c ) {
                                                           ++initialized;
                                                           TEST_ASSERT( c.deadline() == limit );
                                                           // An inner retry scope must restore the initializer's deadline limit.
                                                           c.retry_transaction( []( const handle& ) {}, { .deadline = limit - 1s } );
                                                           c.reset_deadline();
                                                           TEST_ASSERT( c.deadline() == limit );
                                                        },
                                                         .max_connections = 1,
                                                         .reset = session_reset::discard_all } );
      const auto no_work = []( const handle& ) { TEST_FAILED; };
      expect< std::invalid_argument >( [ & ] { pool->retry_transaction( no_work, { .max_attempts = 0, .deadline = expired } ); } );
      expect< timeout_reached >( [ & ] { pool->retry_transaction( no_work, { .deadline = expired } ); } );
      check_count( "initializations", initialized, 0 );
      TEST_ASSERT( pool->statistics().total() == 0 );
      int calls = 0;
      pool->retry_transaction( [ & ]( const handle& tr ) {
         tr->connection()->reset_deadline();
         TEST_ASSERT( tr->connection()->deadline() == limit );
         if( ++calls == 1 ) {
            tr->execute( fail );
         }
      },
                               { .on_retry = [ & ]( auto, const auto& ) { TEST_ASSERT( pool->statistics().idle == 1 ); }, .deadline = limit } );
      report_pool( *pool );
      check_count( "calls", calls, 2 );
      check_count( "initializations", initialized, 2 );
      TEST_ASSERT( pool->statistics().idle == 1 );
   }

   void check_retry_expiry( const std::string& info )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 1 } );
      TEST_ASSERT( pool->add_connection() );
      for( const bool during_callback : { false, true } ) {
         const auto deadline = steady_clock::now() + 150ms;
         int attempts = 0;
         int callbacks = 0;
         const auto logger = std::make_shared< tao::pq::log >();
         if( !during_callback ) {
            logger->connection_pool.release = [ deadline ]( const auto&, const auto& ) {
               std::this_thread::sleep_until( deadline );
            };
         }
         pool->set_log_handler( logger );
         try {
            pool->retry_transaction( [ & ]( const handle& tr ) {
               ++attempts;
               tr->execute( fail );
            },
                                     { .on_retry = [ & ]( auto, const auto& ) {
                                         ++callbacks;
                                         const auto returned = pool->statistics();
                                         TEST_ASSERT( ( returned.idle == 1 ) && ( returned.borrowed == 0 ) );
                                         std::this_thread::sleep_until( deadline );
                                      },
                                       .deadline = deadline } );
            TEST_FAILED;
         }
         catch( const timeout_reached& e ) {
            try {
               std::rethrow_if_nested( e );
               TEST_FAILED;
            }
            catch( const serialization_failure& cause ) {
               TEST_ASSERT( ( cause.sqlstate == "40001" ) && ( cause.diagnostics.detail == "retry test" ) );
            }
         }
         pool->reset_log_handler();
         report_pool( *pool );
         check_count( "attempts", attempts, 1 );
         check_count( "callbacks", callbacks, during_callback ? 1 : 0 );
         TEST_ASSERT( ( pool->statistics().idle == 1 ) && !pool->connection()->deadline() );
      }
   }

   void check_deadline_recovery( const std::string& info )
   {
      for( const bool sql_failure : { false, true } ) {
         const auto c = connection::create( info );
         int attempts = 0;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.send_query.before = [ & ]( const auto&... ) {
            if( !sql_failure ) {
               check_count( "attempts before send", attempts, 0 );
            }
         };
         c->set_log_handler( logger );
         try {
            c->retry_transaction( [ & ]( const handle& tr ) {
               ++attempts;
               if( sql_failure ) {
                  try {
                     tr->execute( fail );
                  }
                  catch( const serialization_failure& ) {
                     c->set_poll_callback( []( auto, auto ) { return poll::status::timeout; } );
                     throw;
                  }
               }
               std::this_thread::sleep_until( *c->deadline() );
            },
                                  { .on_retry = []( auto, const auto& ) { TEST_FAILED; }, .deadline = steady_clock::now() + 150ms } );
            TEST_FAILED;
         }
         catch( const rollback_failed& e ) {
            TEST_ASSERT( e.original_exception && e.rollback_exception );
            if( sql_failure ) {
               expect< serialization_failure >( [ & ] { std::rethrow_exception( e.original_exception ); } );
            }
            else {
               expect< timeout_reached >( [ & ] { std::rethrow_exception( e.original_exception ); } );
            }
            expect< timeout_reached >( [ & ] { std::rethrow_exception( e.rollback_exception ); } );
         }
         check_count( sql_failure ? "conflict attempts" : "expired attempts", attempts, 1 );
         TEST_ASSERT( !c->is_open() && !c->deadline() );
      }

      {
         const auto c = connection::create( info );
         int commits = 0;
         expect< transaction_outcome_unknown >( [ & ] {
            c->retry_transaction(
               [ & ]( const handle& ) {
                  ++commits;
                  c->set_poll_callback( []( auto, auto ) { return poll::status::timeout; } );
               },
               { .deadline = steady_clock::now() + 1min } );
         } );
         check_count( "timed out commits", commits, 1 );
         TEST_ASSERT( !c->is_open() && !c->deadline() );
      }

      // Exhaust the budget while processing the final response separator.
      // Successful commit and the last allowable SQL failure both take precedence.
      for( const bool success : { true, false } ) {
         const auto c = connection::create( info );
         const auto deadline = steady_clock::now() + 150ms;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.get_result.result = [ deadline ]( const connection& source, const PGresult* r ) {
            if( !r && source.is_idle() ) {
               std::this_thread::sleep_until( deadline );
            }
         };
         c->set_log_handler( logger );
         const auto run_attempt = [ & ] {
            return c->retry_transaction( [ & ]( const handle& tr ) {
               if( !success ) {
                  tr->execute( fail );
               }
               return 42;
            },
                                         { .max_attempts = 1, .deadline = deadline } );
         };
         if( success ) {
            TEST_ASSERT( run_attempt() == 42 );
         }
         else {
            expect< serialization_failure >( run_attempt );
         }
         TEST_ASSERT( ( steady_clock::now() >= deadline ) && c->is_idle() && !c->deadline() );
      }
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto c = connection::create( info );
      const auto other = connection::create( info );
      check_options( *c );
      check_failures( *c, *other );
      check_savepoint_recovery( *c );
      check_savepoint_cleanup_failure( info );
      check_exception_propagation( *c );
      check_conflict( *c, *other );
      check_shift_example( c );
      check_pool( info );
      check_pool_exhaustion_on_retry( info );
      check_borrowed_retry( info );
      check_commit( info );
      check_interruption( info );
      check_application_rollback_failure( info );
      check_blocked_rollback( info );
      check_deadline_options( *c );
      check_pool_deadline( info );
      check_retry_expiry( info );
      check_deadline_recovery( info );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
