// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;
   using internal::expect;

   static_assert( internal::valid_attempt< prepare_attempt > );
   static_assert( internal::valid_attempt< describe_attempt > );
   static_assert( internal::valid_attempt< deallocate_attempt > );
   static_assert( std::is_same_v< decltype( std::declval< prepare_attempt& >().poll() ), std::optional< prepared > > );
   static_assert( std::is_same_v< decltype( std::declval< describe_attempt& >().poll() ), std::optional< result > > );
   static_assert( std::is_same_v< decltype( std::declval< deallocate_attempt& >().poll() ), bool > );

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

   void check_description_lifetime()
   {
      auto c = connection::create( internal::test_database() );
      const auto id = c->prepare( "lookup", "SELECT $1::integer AS answer" );
      const auto blocking = c->describe( id );
      const auto polled = complete_attempt( c->describe_start( id ) );
      c.reset();
      for( const auto* description : { &blocking, &polled } ) {
         TEST_ASSERT( ( description->parameters() == 1 ) && ( description->parameter_type( 0 ) == oid::int4 ) );
         TEST_ASSERT( ( description->columns() == 1 ) && ( description->name( 0 ) == "answer" ) );
      }
   }

   void check_commands( connection& c )
   {
      c.execute( "CREATE TEMP TABLE items (id integer)" );
      forbid_wait( c );
      auto start = c.prepare_start( std::string( "lookup" ), std::string( "SELECT $1::integer AS answer" ) );
      TEST_ASSERT( ( start.interest().socket == c.socket() ) && start.interest().read );
      auto moved = std::move( start );
      inactive( start );
      auto id = complete_attempt( moved );
      inactive( moved );
      TEST_ASSERT( id.name() == "lookup" );
      auto describe = c.describe_start( id );
      auto inspect = std::move( describe );
      inactive( describe );
      std::optional< result > description;
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !( description = inspect.poll() ) ) {
         internal::wait_for_interest( inspect.interest(), deadline );
      }
      const auto& d = *description;
      inactive( inspect );
      TEST_ASSERT( d.empty() && ( d.parameters() == 1 ) && ( d.parameter_type( 0 ) == oid::int4 ) );
      TEST_ASSERT( ( d.columns() == 1 ) && ( d.name( 0 ) == "answer" ) && ( d.type( 0 ) == oid::int4 ) );
      TEST_ASSERT( complete_attempt( c.describe_start( std::string_view( "lookup_more", 6 ) ) ).columns() == 1 );
      expect< duplicate_prepared_statement >( [ & ] { complete_attempt( c.prepare_start( "lookup", "SELECT 0" ) ); } );
      TEST_ASSERT( c.is_idle() );
      auto close = c.deallocate_start( id );
      id = prepared( "other" );
      auto remove = std::move( close );
      inactive( close );
      complete_attempt( remove );
      inactive( remove );
      auto missing = c.describe_start( "lookup" );
      expect< invalid_sql_statement_name >( [ & ] { complete_attempt( missing ); } );
      inactive( missing );
      complete_attempt( c.deallocate_start( "lookup" ) );
      TEST_ASSERT( c.is_idle() );
      try {
         complete_attempt( c.prepare_start( "broken", "SELECT FROM" ) );
         TEST_FAILED;
      }
      catch( const syntax_error& e ) {
         TEST_ASSERT( ( e.sqlstate == "42601" ) && e.diagnostics.message_primary.has_value() );
      }
      const auto insert = complete_attempt( c.prepare_start( "lookup", "INSERT INTO items VALUES ($1)" ) );
      TEST_ASSERT( complete_attempt( c.describe_start( insert ) ).columns() == 0 );
      TEST_ASSERT( d.name( 0 ) == "answer" );
   }

   void expect_conflict( const std::string_view message, const auto& operation )
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const std::logic_error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( std::logic_error ) );
         TEST_ASSERT( e.what() == message );
      }
   }

   void check_exclusive( connection& c )
   {
      expect< std::invalid_argument >( [ & ] { return c.prepare_start( "bad\0name", "SELECT 1" ); } );
      expect< std::invalid_argument >( [ & ] { return c.prepare_start( "ok", "SELECT 1\0hidden" ); } );
      expect< std::invalid_argument >( [ & ] { return c.describe_start( "" ); } );
      expect< std::invalid_argument >( [ & ] { return c.deallocate_start( "bad\0name" ); } );
      const auto pl = c.pipeline();
      expect( [ & ] { return c.prepare_start( "p", "SELECT 1" ); } );
      expect( [ & ] { return c.describe_start( "p" ); } );
      expect( [ & ] { return c.deallocate_start( "p" ); } );
      pl->finish();
      const auto tr = c.transaction();
      tr->send( "SELECT 42" );
      expect< std::logic_error >( [ & ] { return c.prepare_start( "p", "SELECT 0" ); } );
      expect< std::logic_error >( [ & ] { return c.describe_start( "p" ); } );
      expect< std::logic_error >( [ & ] { return c.deallocate_start( "p" ); } );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );
      auto child_start = tr->subtransaction_start();
      expect_conflict( "connection reserved by a nonblocking transaction operation", [ & ] { return c.prepare_start( "p", "SELECT 1" ); } );
      const auto child = complete_attempt( child_start );
      auto attempt = c.prepare_start( "p", "SELECT 42" );
      expect( [ & ] { return c.prepare_start( "q", "SELECT 0" ); } );
      expect( [ & ] { return c.describe( "p" ); } );
      expect( [ & ] { c.deallocate( "p" ); } );
      expect( [ & ] { return c.transaction_start(); } );
      expect( [ & ] { return child->commit_start(); } );
      expect( [ & ] { child->rollback(); } );
      expect( [ & ] { child->send( "SELECT 1" ); } );
      expect( [ & ] { return child->try_get_result(); } );
      expect_conflict( "connection reserved by a nonblocking prepared statement operation", [ & ] { return c.try_flush(); } );
      expect( [ & ] { c.consume_input(); } );
      expect( [ & ] { return c.is_busy(); } );
      expect( [ & ] { return child->pipeline(); } );
      const auto id = complete_attempt( attempt );
      TEST_ASSERT( child->execute( id ).as< int >() == 42 );
      expect< invalid_sql_statement_name >( [ & ] { complete_attempt( c.describe_start( "absent" ) ); } );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      // Prepared commands still reach the server in an aborted transaction.
      expect< in_failed_sql_transaction >( [ & ] { complete_attempt( c.prepare_start( "aborted", "SELECT 1" ) ); } );
      complete_attempt( child->rollback_start() );
      TEST_ASSERT( complete_attempt( c.describe_start( id ) ).columns() == 1 );
      complete_attempt( c.deallocate_start( id ) );
      tr->commit();
   }

   void check_identifier_storage( connection& c, const auto& id )
   {
      const auto* expected = id.name().data();
      const auto logger = std::make_shared< tao::pq::log >();
      int preparations = 0;
      int descriptions = 0;
      int closes = 0;
      logger->connection.send_prepare.before = [ & ]( const auto&, const char*, const char* ) {
         expect_conflict( "cannot access the connection protocol during a callback", [ & ] { return c.try_flush(); } );
         ++preparations;
      };
      logger->connection.send_describe_prepared.before = [ & ]( const auto&, const char* sent ) {
         TEST_ASSERT( sent == expected );
         ++descriptions;
      };
      logger->connection.send_close_prepared.before = [ & ]( const auto&, const char* sent ) {
         TEST_ASSERT( sent == expected );
         ++closes;
      };
      c.set_log_handler( logger );
      c.prepare( id.name(), "SELECT 1 AS first" );
      TEST_ASSERT( c.describe( id ).name( 0 ) == "first" );
      c.deallocate( id );
      c.prepare( id.name(), "SELECT 2 AS second" );
      TEST_ASSERT( complete_attempt( c.describe_start( id ) ).name( 0 ) == "second" );
      complete_attempt( c.deallocate_start( id ) );
      c.reset_log_handler();
      TEST_ASSERT( ( preparations == 2 ) && ( descriptions == 2 ) && ( closes == 2 ) );
      expect< invalid_sql_statement_name >( [ & ] { (void)c.describe( id ); } );
   }

   void check_arguments( connection& c )
   {
      const auto logger = std::make_shared< tao::pq::log >();
      constexpr char expected_name[] = "prefix.SELECT";
      std::string text = expected_name;
      const auto* sql = text.c_str() + 7;
      bool checked = false;
      logger->connection.send_prepare.before = [ & ]( const auto&, const char* name, const char* query ) {
         TEST_ASSERT( ( std::string_view( name ) == expected_name ) && ( std::string_view( query ) == "SELECT" ) );
         // Exclusive access takes precedence over the callback restriction for protocol operations.
         expect_conflict( "connection reserved by a nonblocking prepared statement operation", [ & ] { return c.try_flush(); } );
         expect_conflict( "cannot close the connection during a callback", [ & ] { c.close(); } );
         checked = true;
      };
      c.set_log_handler( logger );
      auto attempt = c.prepare_start( static_cast< std::string&& >( text ), sql );
      TEST_ASSERT( checked && ( text == expected_name ) );
      // The SQL points into the name, but neither input is needed while polling.
      text.assign( 1024, 'x' );
      auto id = complete_attempt( attempt );
      TEST_ASSERT( id.name() == expected_name );
      auto describe = c.describe_start( id );
      id = prepared( "other" );
      TEST_ASSERT( complete_attempt( describe ).columns() == 0 );
      std::string name = expected_name;
      logger->connection.send_close_prepared.before = [ & ]( const auto&, const char* sent ) {
         name.clear();
         TEST_ASSERT( std::string_view( sent ) == expected_name );
      };
      complete_attempt( c.deallocate_start( std::move( name ) ) );
      c.reset_log_handler();
      expect< invalid_sql_statement_name >( [ & ] { (void)c.describe( expected_name ); } );
   }

   void check_lifetime( connection_pool& pool )
   {
      auto c = pool.connection();
      auto attempt = c->prepare_start( "answer", "SELECT 42 AS value" );
      c.reset();
      TEST_ASSERT( pool.statistics().borrowed == 1 );
      const auto id = complete_attempt( attempt );
      TEST_ASSERT( pool.statistics().idle == 1 );
      auto missing = pool.connection()->describe_start( "absent" );
      expect< invalid_sql_statement_name >( [ & ] { complete_attempt( missing ); } );
      inactive( missing );
      const auto stats = pool.statistics();
      TEST_ASSERT( ( stats.idle == 1 ) && ( stats.borrowed == 0 ) );
      const auto snapshot = complete_attempt( pool.connection()->describe_start( id ) );
      TEST_ASSERT( pool.statistics().idle == 1 );
      {
         auto abandoned = pool.connection()->deallocate_start( id );
         abandoned = pool.connection()->deallocate_start( "other" );
         TEST_ASSERT( pool.statistics().borrowed == 1 );
      }
      TEST_ASSERT( pool.statistics().total() == 0 );
      TEST_ASSERT( snapshot.name( 0 ) == "value" );
   }

   void check_transaction_release( connection& c, const bool fail )
   {
      auto tr = c.transaction();
      const std::weak_ptr weak = tr;
      forbid_wait( c );
      int abandoned = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
      c.set_log_handler( logger );
      auto attempt = c.prepare_start( "p", fail ? "SELECT FROM" : "SELECT 1" );
      tr.reset();
      TEST_ASSERT( !weak.expired() && c.is_open() );
      if( fail ) {
         expect< syntax_error >( [ & ] { complete_attempt( attempt ); } );
      }
      else {
         TEST_ASSERT( complete_attempt( attempt ).name() == "p" );
      }
      inactive( attempt );
      TEST_ASSERT( weak.expired() && !c.is_open() && ( abandoned == 1 ) );
      c.reset_log_handler();
   }

   void check_nested_release( connection& c )
   {
      auto parent = c.transaction();
      auto child = parent->subtransaction();
      const std::weak_ptr outer = parent->weak_from_this();
      const std::weak_ptr inner = child->weak_from_this();
      forbid_wait( c );
      auto attempt = c.prepare_start( "nested", "SELECT 42" );
      child.reset();
      parent.reset();
      TEST_ASSERT( !inner.expired() && !outer.expired() );
      TEST_ASSERT( complete_attempt( attempt ).name() == "nested" );
      TEST_ASSERT( inner.expired() && outer.expired() && !c.is_open() );
   }

   void check_callback( connection& c )
   {
      forbid_wait( c );
      auto attempt = c.prepare_start( "p", "SELECT 1" );
      bool checked = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.is_busy.before = [ & ]( const auto& ) {
         expect( [ & ] { return attempt.poll(); } );
         checked = true;
      };
      c.set_log_handler( logger );
      const auto id = complete_attempt( attempt );
      c.reset_log_handler();
      TEST_ASSERT( checked && ( id.name() == "p" ) );
      inactive( attempt );
      TEST_ASSERT( complete_attempt( c.describe_start( id ) ).columns() == 1 );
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
            internal::wait_for_interest( attempt.interest(), deadline );
         }
      }
      // The new owner must resume with the first result still buffered.
      auto resumed = std::move( attempt );
      inactive( attempt );
      TEST_ASSERT( !resumed.poll() );
      TEST_ASSERT( resumed.interest().read && !resumed.interest().write );
      if( disconnect ) {
         TEST_ASSERT( blocker->execute( "SELECT pg_terminate_backend($1)", c.backend_pid() ).as< bool >() );
      }
      else {
         blocker->rollback();
      }
      expect< error >( [ & ] { complete_attempt( resumed ); } );
      inactive( resumed );
      TEST_ASSERT( injected && !c.is_open() );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_description_lifetime();
      check_commands( *connection::create( info ) );
      check_exclusive( *connection::create( info ) );
      {
         using namespace tao::pq::literals;
         constexpr auto literal = "42.caf\xc3\xa9: statement-with-spaces"_prepared;
         const auto c = connection::create( info );
         check_identifier_storage( *c, literal );
         check_identifier_storage( *c, prepared( literal ) );
      }
      check_arguments( *connection::create( info ) );
      check_lifetime( *connection_pool::create( info ) );
      check_transaction_release( *connection::create( info ), false );
      check_transaction_release( *connection::create( info ), true );
      check_nested_release( *connection::create( info ) );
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
