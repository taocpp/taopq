// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/prepared_attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"
#include "utils/transaction_attempt.hpp"

#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   template< typename T >
   constexpr bool valid_attempt = !std::is_default_constructible_v< T > && !std::is_copy_constructible_v< T > && !std::is_copy_assignable_v< T > && std::is_nothrow_move_constructible_v< T > && std::is_nothrow_move_assignable_v< T > && std::is_nothrow_destructible_v< T >;

   static_assert( valid_attempt< prepare_attempt > );
   static_assert( valid_attempt< describe_attempt > );
   static_assert( valid_attempt< deallocate_attempt > );
   static_assert( std::is_same_v< decltype( std::declval< prepare_attempt& >().poll() ), std::optional< prepared > > );
   static_assert( std::is_same_v< decltype( std::declval< describe_attempt& >().poll() ), std::optional< result > > );
   static_assert( std::is_same_v< decltype( std::declval< deallocate_attempt& >().poll() ), bool > );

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

   using internal::complete_prepared_attempt;
   using internal::complete_transaction_attempt;

   void forbid_wait( connection& c )
   {
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( int, bool, int ) -> poll::status { TEST_FAILED; } );
   }

   void check_commands( connection& c )
   {
      c.execute( "CREATE TEMP TABLE items (id integer)" );
      forbid_wait( c );
      auto start = c.prepare_start( std::string( "lookup" ), std::string( "SELECT $1::integer AS answer" ) );
      TEST_ASSERT( start.socket() == c.socket() );
      auto moved = std::move( start );
      inactive( start );
      const auto id = complete_prepared_attempt( moved );
      inactive( moved );
      TEST_ASSERT( id.name() == "lookup" );
      auto describe = c.describe_start( id );
      auto inspect = std::move( describe );
      inactive( describe );
      const auto d = complete_prepared_attempt( inspect );
      inactive( inspect );
      TEST_ASSERT( d.empty() && d.parameters() == 1 && d.parameter_type( 0 ) == oid::int4 );
      TEST_ASSERT( d.columns() == 1 && d.name( 0 ) == "answer" && d.type( 0 ) == oid::int4 );
      TEST_ASSERT( complete_prepared_attempt( c.describe_start( std::string_view( "lookup_more", 6 ) ) ).columns() == 1 );
      expect< duplicate_prepared_statement >( [ & ] { complete_prepared_attempt( c.prepare_start( "lookup", "SELECT 0" ) ); } );
      TEST_ASSERT( c.is_idle() );
      auto close = c.deallocate_start( id );
      auto remove = std::move( close );
      inactive( close );
      complete_prepared_attempt( remove );
      inactive( remove );
      complete_prepared_attempt( c.deallocate_start( "lookup" ) );
      auto missing = c.describe_start( id );
      expect< invalid_sql_statement_name >( [ & ] { complete_prepared_attempt( missing ); } );
      inactive( missing );
      TEST_ASSERT( c.is_idle() );
      try {
         complete_prepared_attempt( c.prepare_start( "broken", "SELECT FROM" ) );
         TEST_FAILED;
      }
      catch( const syntax_error& e ) {
         TEST_ASSERT( e.sqlstate == "42601" && e.diagnostics.message_primary.has_value() );
      }
      const auto insert = complete_prepared_attempt( c.prepare_start( "lookup", "INSERT INTO items VALUES ($1)" ) );
      TEST_ASSERT( complete_prepared_attempt( c.describe_start( insert ) ).columns() == 0 );
      TEST_ASSERT( d.name( 0 ) == "answer" );
   }

   void check_exclusive( connection& c )
   {
      expect< std::invalid_argument >( [ & ] { return c.prepare_start( "bad name", "SELECT 1" ); } );
      expect< std::invalid_argument >( [ & ] { return c.prepare_start( "ok", "SELECT 1\0hidden" ); } );
      expect< std::invalid_argument >( [ & ] { return c.describe_start( "" ); } );
      expect< std::invalid_argument >( [ & ] { return c.deallocate_start( "bad\0name" ); } );
      c.enter_pipeline_mode();
      expect( [ & ] { return c.prepare_start( "p", "SELECT 1" ); } );
      expect( [ & ] { return c.describe_start( "p" ); } );
      expect( [ & ] { return c.deallocate_start( "p" ); } );
      c.exit_pipeline_mode();
      const auto tr = c.transaction();
      tr->send( "SELECT 42" );
      expect< connection_error >( [ & ] { return c.prepare_start( "p", "SELECT 0" ); } );
      expect< connection_error >( [ & ] { return c.describe_start( "p" ); } );
      expect< connection_error >( [ & ] { return c.deallocate_start( "p" ); } );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );
      auto child_start = tr->subtransaction_start();
      expect( [ & ] { return c.prepare_start( "p", "SELECT 1" ); } );
      const auto child = complete_transaction_attempt( child_start );
      auto attempt = c.prepare_start( "p", "SELECT 42" );
      expect( [ & ] { return c.prepare_start( "q", "SELECT 0" ); } );
      expect( [ & ] { return c.describe( "p" ); } );
      expect( [ & ] { c.deallocate( "p" ); } );
      expect( [ & ] { return c.transaction_start(); } );
      expect( [ & ] { return child->commit_start(); } );
      expect( [ & ] { child->rollback(); } );
      expect( [ & ] { child->send( "SELECT 1" ); } );
      expect( [ & ] { return child->try_get_result(); } );
      expect( [ & ] { return c.flush(); } );
      expect( [ & ] { c.consume_input(); } );
      expect( [ & ] { return c.is_busy(); } );
      expect( [ & ] { c.enter_pipeline_mode(); } );
      const auto id = complete_prepared_attempt( attempt );
      TEST_ASSERT( child->execute( id ).as< int >() == 42 );
      expect< invalid_sql_statement_name >( [ & ] { complete_prepared_attempt( c.describe_start( "absent" ) ); } );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      complete_transaction_attempt( child->rollback_start() );
      TEST_ASSERT( complete_prepared_attempt( c.describe_start( id ) ).columns() == 1 );
      complete_prepared_attempt( c.deallocate_start( id ) );
      tr->commit();
   }

   void check_arguments( connection& c )
   {
      const auto logger = std::make_shared< tao::pq::log >();
      std::string text = "prefix_SELECT";
      const auto* sql = text.c_str() + 7;
      logger->connection.send_prepare.before = [ & ]( const auto&, const char* name, const char* query ) {
         text.assign( 1024, 'x' );
         TEST_ASSERT( std::string_view( name ) == "prefix_SELECT" && std::string_view( query ) == "SELECT" );
         expect( [ & ] { c.close(); } );
      };
      c.set_log_handler( logger );
      auto id = complete_prepared_attempt( c.prepare_start( std::move( text ), sql ) );
      TEST_ASSERT( id.name() == "prefix_SELECT" );
      logger->connection.send_describe_prepared.before = [ & ]( const auto&, const char* name ) {
         id = prepared( "other" );
         TEST_ASSERT( std::string_view( name ) == "prefix_SELECT" );
      };
      TEST_ASSERT( complete_prepared_attempt( c.describe_start( id ) ).columns() == 0 );
      std::string name = "prefix_SELECT";
      logger->connection.send_close_prepared.before = [ & ]( const auto&, const char* sent ) {
         name.clear();
         TEST_ASSERT( std::string_view( sent ) == "prefix_SELECT" );
      };
      complete_prepared_attempt( c.deallocate_start( std::move( name ) ) );
      c.reset_log_handler();
      expect< invalid_sql_statement_name >( [ & ] { (void)c.describe( "prefix_SELECT" ); } );
   }

   void check_lifetime( connection_pool& pool )
   {
      auto c = pool.connection();
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_prepare.before = [ & ]( const auto&... ) { c.reset(); };
      c->set_log_handler( logger );
      auto attempt = c->prepare_start( "answer", "SELECT 42 AS value" );
      TEST_ASSERT( !c && pool.attached() == 1 );
      const auto id = complete_prepared_attempt( attempt );
      TEST_ASSERT( pool.size() == 1 );
      const auto snapshot = complete_prepared_attempt( pool.connection()->describe_start( id ) );
      TEST_ASSERT( pool.size() == 1 );
      {
         auto abandoned = pool.connection()->deallocate_start( id );
         abandoned = pool.connection()->deallocate_start( "other" );
         TEST_ASSERT( pool.attached() == 1 );
      }
      TEST_ASSERT( pool.empty() && pool.attached() == 0 );
      TEST_ASSERT( snapshot.name( 0 ) == "value" );
   }

   void check_transaction_release( connection& c )
   {
      auto tr = c.transaction();
      const std::weak_ptr weak = tr;
      forbid_wait( c );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_prepare.before = [ & ]( const auto&... ) { tr.reset(); };
      c.set_log_handler( logger );
      auto attempt = c.prepare_start( "p", "SELECT 1" );
      TEST_ASSERT( !weak.expired() && c.is_open() );
      TEST_ASSERT( complete_prepared_attempt( attempt ).name() == "p" );
      TEST_ASSERT( weak.expired() && !c.is_open() );
   }

   void check_callback( connection& c )
   {
      forbid_wait( c );
      std::optional< prepare_attempt > attempt( c.prepare_start( "p", "SELECT 1" ) );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.is_busy.before = [ & ]( const auto& ) {
         if( attempt ) {
            expect( [ & ] { return attempt->poll(); } );
            attempt.reset();
         }
      };
      c.set_log_handler( logger );
      const auto id = attempt->poll();
      TEST_ASSERT( !attempt && ( id ? id->name() == "p" : !c.is_open() ) );
      c.reset_log_handler();
   }

   void check_failure( connection& c )
   {
      const auto id = c.prepare( "p", "SELECT 1" );
      auto attempt = c.describe_start( id );
      c.close();
      expect< connection_error >( [ & ] { return attempt.poll(); } );
      inactive( attempt );
      expect< connection_error >( [ & ] { return c.prepare_start( "q", "SELECT 1" ); } );
   }

   void check_interrupted_response( connection& c, connection& other, const bool disconnect )
   {
      const auto logger = std::make_shared< tao::pq::log >();
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17422, $1::integer)", c.backend_pid() );
      bool injected = false;
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* r ) {
         if( r && !injected ) {
            injected = true;
            auto* raw = c.underlying_raw_ptr();
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            // Substitute a blocked query for the separator after CommandComplete.
            TEST_ASSERT( PQsendQuery( raw, "SELECT pg_advisory_xact_lock(17422, pg_backend_pid())" ) == 1 );
         }
      };
      c.set_log_handler( logger );
      forbid_wait( c );
      auto attempt = c.prepare_start( "bad_response", "SELECT 1" );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !injected ) {
         TEST_ASSERT( !attempt.poll() );
         if( !injected ) {
            TEST_ASSERT( PQsocketPoll( attempt.socket(), true, attempt.wait_for_write(), deadline ) == 1 );
         }
      }
      TEST_ASSERT( !attempt.poll() );
      if( disconnect ) {
         TEST_ASSERT( blocker->execute( "SELECT pg_terminate_backend($1)", c.backend_pid() ).as< bool >() );
      }
      else {
         blocker->rollback();
      }
      expect< error >( [ & ] { complete_prepared_attempt( attempt ); } );
      inactive( attempt );
      TEST_ASSERT( injected && !c.is_open() );
   }

   void run()
   {
      const auto info = internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      check_commands( *connection::create( info ) );
      check_exclusive( *connection::create( info ) );
      check_arguments( *connection::create( info ) );
      check_lifetime( *connection_pool::create( info ) );
      check_transaction_release( *connection::create( info ) );
      check_callback( *connection::create( info ) );
      check_failure( *connection::create( info ) );
      for( const bool disconnect : { false, true } ) {
         check_interrupted_response( *connection::create( info ), *connection::create( info ), disconnect );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
