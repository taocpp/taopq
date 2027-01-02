// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   constexpr auto emit = "DO $$ BEGIN RAISE NOTICE 'first'; END $$";
   constexpr auto pair_sql = "DO $$ BEGIN RAISE NOTICE 'first'; RAISE WARNING 'second'; END $$";

   void expect_logic_error( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
      }
   }

   auto collect_notices( tao::pq::connection& c,
                         const std::string& sql )
      -> std::vector< tao::pq::notice >
   {
      std::vector< tao::pq::notice > messages;
      const auto previous = c.notice_handler();
      c.set_notice_handler(
         [ &messages ]( const tao::pq::notice& n ) {
            messages.push_back( n );
         } );

      try {
         c.execute( sql );
      }
      catch( ... ) {
         c.set_notice_handler( previous );
         throw;
      }
      c.set_notice_handler( previous );

      if( auto failure = c.take_notice_exception() ) {
         std::rethrow_exception( failure );
      }
      return messages;
   }

   void check_collection( connection& c )
   {
      c.set_notice_handler( []( const notice& ) { TEST_FAILED; } );
      const auto original = c.notice_handler();
      try {
         (void)collect_notices( c, "SELECT 1 / 0" );
         TEST_FAILED;
      }
      catch( const division_by_zero& ) {
      }
      TEST_ASSERT( c.notice_handler() == original );
      const auto messages = collect_notices( c, emit );
      TEST_ASSERT( c.notice_handler() == original );
      TEST_ASSERT( messages.size() == 1 );
      TEST_ASSERT( messages.front().diagnostics.message_primary == "first" );
      c.reset_notice_handler();
      (void)collect_notices( c, emit );
      TEST_ASSERT( !c.notice_handler() );
   }

   void check_diagnostics( const std::string& info )
   {
      std::vector< notice > received;
      {
         const auto c = connection::create( info );
         c->execute( "SET client_min_messages = notice" );
         TEST_ASSERT( !c->notice_handler() );
         c->set_notice_handler( [ & ]( const notice& n ) { received.push_back( n ); } );
         c->execute( "DO $$ BEGIN RAISE NOTICE 'caf\xc3\xa9'; RAISE WARNING 'warning' "
                     "USING ERRCODE = '01000', DETAIL = 'more', HINT = 'help', TABLE = 'items'; END $$" );
         c->execute( "DROP TABLE IF EXISTS pg_temp.taopq_missing_notice_table" );
         TEST_ASSERT( !c->take_notice_exception() );
      }
      TEST_ASSERT( received.size() == 3 );
      TEST_ASSERT( received[ 0 ].diagnostics.severity == "NOTICE" );
      TEST_ASSERT( received[ 0 ].diagnostics.message_primary == "caf\xc3\xa9" );
      TEST_ASSERT( !received[ 0 ].diagnostics.detail );
      const auto& warning = received[ 1 ];
      TEST_ASSERT( warning.message.contains( "warning" ) );
      TEST_ASSERT( warning.sqlstate == "01000" );
      TEST_ASSERT( warning.diagnostics.severity == "WARNING" );
      TEST_ASSERT( warning.diagnostics.message_primary == "warning" );
      TEST_ASSERT( warning.diagnostics.detail == "more" );
      TEST_ASSERT( warning.diagnostics.hint == "help" );
      TEST_ASSERT( warning.diagnostics.context );
      TEST_ASSERT( warning.diagnostics.table_name == "items" );
      TEST_ASSERT( received[ 2 ].diagnostics.severity == "NOTICE" );
   }

   void check_handlers( const std::string& info )
   {
      unsigned defaults = 0;
      const auto owner = connection::create( info );
      auto& c = *owner;
      c.execute( "SET client_min_messages = notice" );
      using handler = std::function< void( const notice& ) >;
      static_assert( std::copyable< notice > );
      static_assert( std::same_as< decltype( c.notice_handler() ), std::shared_ptr< const handler > > );
      static_assert( noexcept( c.notice_handler() ) );
      static_assert( noexcept( c.reset_notice_handler() ) );
      static_assert( noexcept( c.take_notice_exception() ) );

      PQsetNoticeProcessor( c.underlying_raw_ptr(), []( void* p, const char* ) { ++*static_cast< unsigned* >( p ); }, &defaults );
      c.execute( emit );
      TEST_ASSERT( defaults == 1 );
      const auto previous = PQsetNoticeReceiver( c.underlying_raw_ptr(), nullptr, nullptr );
      std::vector< std::string > events;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.notice = [ & ]( const connection& source, const notice& n ) {
         TEST_ASSERT( &source == &c );
         TEST_ASSERT( PQsetNoticeReceiver( c.underlying_raw_ptr(), nullptr, nullptr ) == previous );
         events.push_back( *n.diagnostics.message_primary );
         expect_logic_error( [ & ] { (void)c.is_busy(); } );
         throw 42;
      };
      c.set_log_handler( logger );
      c.set_notice_handler( [ & ]( const notice& ) {
         events.emplace_back( "old" );
         c.set_notice_handler( [ & ]( const notice& ) {
            events.emplace_back( "new" );
            c.reset_notice_handler();
         } );
      } );
      c.execute( pair_sql );
      TEST_ASSERT( events == std::vector< std::string >{ "first", "old", "second", "new" } );
      TEST_ASSERT( !c.notice_handler() && !c.take_notice_exception() );
      c.execute( emit );
      TEST_ASSERT( ( events.size() == 5 ) && ( defaults == 1 ) );
      c.reset_log_handler();
      unsigned calls = 0;
      c.set_notice_handler( [ &, count = 0U ]( const notice& ) mutable { calls = ++count; } );
      const auto snapshot = c.notice_handler();
      c.execute( pair_sql );
      TEST_ASSERT( calls == 2 );
      c.set_notice_handler( {} );
      ( *snapshot )( notice{} );
      TEST_ASSERT( calls == 3 );
      static_assert( noexcept( c.set_notice_handler( snapshot ) ) );
      c.set_notice_handler( snapshot );
      c.execute( emit );
      TEST_ASSERT( calls == 4 );
      c.set_notice_handler( std::make_shared< const handler >() );
      TEST_ASSERT( !c.notice_handler() );
      c.execute( emit );
      TEST_ASSERT( defaults == 2 );

      PQsetNoticeReceiver( c.underlying_raw_ptr(), []( void* p, const PGresult* ) { ++*static_cast< unsigned* >( p ); }, &defaults );
      c.set_notice_handler( []( const notice& ) { TEST_FAILED; } );
      c.execute( emit );
      TEST_ASSERT( defaults == 3 );
   }

   void check_exceptions( connection& c )
   {
      int calls = 0;
      c.set_notice_handler( [ & ]( const notice& ) { throw ++calls; } );
      c.execute( pair_sql );
      TEST_ASSERT( ( calls == 2 ) && !c.take_notification_exception() );
      c.reset_notice_handler();
      const auto failure = c.take_notice_exception();
      TEST_ASSERT( failure && !c.take_notice_exception() );
      try {
         std::rethrow_exception( failure );
      }
      catch( int i ) {
         TEST_ASSERT( i == 1 );
      }
      c.set_notice_handler( []( const notice& ) { throw 7; } );
      try {
         c.execute( "DO $$ BEGIN RAISE WARNING 'Good news, everyone!'; PERFORM 1/0; END $$" );
         TEST_FAILED;
      }
      catch( const division_by_zero& ) {
         TEST_ASSERT( c.take_notice_exception() );
      }

      c.execute( "CREATE TEMP TABLE notice_test (id integer)" );
      c.execute( "CREATE FUNCTION pg_temp.notice_commit() RETURNS trigger LANGUAGE plpgsql AS $$ "
                 "BEGIN RAISE NOTICE 'committing'; RETURN NEW; END $$" );
      c.execute( "CREATE CONSTRAINT TRIGGER notice_commit AFTER INSERT ON notice_test DEFERRABLE INITIALLY DEFERRED "
                 "FOR EACH ROW EXECUTE PROCEDURE pg_temp.notice_commit()" );
      const auto tr = c.transaction();
      c.set_notice_handler( []( const notice& ) { throw 7; } );
      tr->execute( "INSERT INTO notice_test VALUES (1)" );
      TEST_ASSERT( !c.take_notice_exception() );
      tr->commit();
      TEST_ASSERT( !tr->connection() && c.take_notice_exception() );
      TEST_ASSERT( c.execute( "SELECT id FROM notice_test" ).as< int >() == 1 );
      c.reset_notice_handler();
   }

   void check_operations( connection& c )
   {
      c.execute( "CREATE FUNCTION pg_temp.emit_notice(i integer) RETURNS integer LANGUAGE plpgsql AS $$ "
                 "BEGIN RAISE NOTICE 'row %', i; RETURN i; END $$" );
      const auto prepared = c.prepare( "emit_notice", "SELECT pg_temp.emit_notice(i) FROM generate_series(1,3) i" );
      int calls = 0;
      c.set_notice_handler( [ & ]( const notice& ) {
         ++calls;
         expect_logic_error( [ & ] { c.execute( "SELECT 1" ); } );
         expect_logic_error( [ & ] { c.read_and_dispatch_notifications(); } );
         expect_logic_error( [ & ] { c.consume_input(); } );
         expect_logic_error( [ & ] { (void)c.quote_identifier( "test" ); } );
      } );
      const auto tr = c.transaction();
      const auto child = tr->subtransaction();
      TEST_ASSERT( ( child->execute( prepared ).size() == 3 ) && ( calls == 3 ) );
      child->commit();
      for( const int chunk_size : { 1, 2 } ) {
         calls = 0;
         tr->send( prepared );
         tr->set_chunk_mode( { .rows_per_chunk = chunk_size } );
         while( !tr->get_result().empty() ) {
         }
         TEST_ASSERT( calls == 3 );
      }
      calls = 0;
      {
         table_reader reader( tr, "COPY (SELECT pg_temp.emit_notice(i) FROM generate_series(1,3) i) TO STDOUT" );
         TEST_ASSERT( reader.as_container< std::vector< int > >() == std::vector< int >{ 1, 2, 3 } );
         TEST_ASSERT( calls == 3 );
      }
      {
         tr->execute( "CREATE TEMP TABLE notice_copy (id integer DEFAULT pg_temp.emit_notice(4), value integer)" );
         table_writer writer( tr, "COPY notice_copy (value) FROM STDIN" );
         writer.insert( 42 );
         TEST_ASSERT( writer.finish() == 1 );
         TEST_ASSERT( calls == 4 );
      }
      {
         const auto pl = tr->pipeline();
         pl->send( prepared );
         pl->send( emit );
         pl->sync();
         TEST_ASSERT( pl->get_result().size() == 3 );
         (void)pl->get_result();
         pl->consume_sync();
         pl->finish();
         TEST_ASSERT( calls == 8 );
      }
      TEST_ASSERT( !c.take_notice_exception() );
      c.reset_notice_handler();
      tr->rollback();
      TEST_ASSERT( c.is_idle() );
   }

   void check_receiver_restoration( connection& c )
   {
      auto* raw = c.underlying_raw_ptr();
      const auto receiver = PQsetNoticeReceiver( raw, nullptr, nullptr );
      const auto check_receiver = [ & ] { TEST_ASSERT( PQsetNoticeReceiver( raw, nullptr, nullptr ) == receiver ); };
      int notices = 0;
      c.set_notice_handler( [ & ]( const notice& ) {
         check_receiver();
         ++notices;
      } );
      c.execute( emit );
      check_receiver();
      {
         table_reader reader( c.direct(), "COPY (SELECT 42) TO STDOUT" );
         TEST_ASSERT( reader.as_container< std::vector< int > >() == std::vector< int >{ 42 } );
         check_receiver();
      }

      // Queue a notification without triggering taoPQ's automatic delivery.
      c.listen( "taopq_receiver" );
      bool delivered = false;
      c.set_notification_handler( [ & ]( const notification& ) {
         check_receiver();
         delivered = true;
      } );
      PQclear( PQexec( raw, "NOTIFY taopq_receiver" ) );
      c.read_and_dispatch_notifications();
      TEST_ASSERT( delivered );
      check_receiver();
      c.reset_notification_handler();
      c.unlisten( "taopq_receiver" );
      c.execute( emit );
      TEST_ASSERT( ( notices == 2 ) && !c.take_notice_exception() );
      c.reset_notice_handler();
   }

   void check_retained_result( const std::string& info )
   {
      const auto retained = [ & ] {
         const auto c = connection::create( info );
         c->set_notice_handler( []( const notice& ) { TEST_FAILED; } );
         return c->execute( "SELECT 42" );
      }();
      // An invalid native row index invokes the result's inherited notice receiver.
      TEST_ASSERT( PQgetvalue( retained.underlying_raw_ptr(), 1, 0 ) == nullptr );
      TEST_ASSERT( retained.as< int >() == 42 );
   }

   void check_pool( const std::string& info )
   {
      const auto pool = connection_pool::create( info, { .initialize = []( connection& c ) {
                                                           c.execute( "SET client_min_messages = notice" );
                                                           c.set_notice_handler( []( const notice& ) { throw 1; } );
                                                           c.execute( emit );
                                                        },
                                                         .max_connections = 1 } );
      unsigned logs = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.notice = [ & ]( const auto&, const notice& ) { ++logs; };
      pool->set_log_handler( logger );
      auto c = pool->connection();
      TEST_ASSERT( ( logs == 1 ) && !c->notice_handler() && !c->take_notice_exception() );
      auto* raw = c->underlying_raw_ptr();
      c->set_notice_handler( []( const notice& ) { throw 2; } );
      c->execute( emit );
      const auto old = c->execute( "SELECT 1" );
      c.reset();
      TEST_ASSERT( pool->statistics().idle == 1 );
      c = pool->connection();
      TEST_ASSERT( c->underlying_raw_ptr() == raw );
      TEST_ASSERT( !c->notice_handler() && !c->take_notice_exception() );
      c->set_notice_handler( []( const notice& ) { TEST_FAILED; } );
      TEST_ASSERT( PQgetvalue( old.underlying_raw_ptr(), 1, 0 ) == nullptr );
      TEST_ASSERT( logs == 2 );
      c.reset();
      pool->execute( emit );
      TEST_ASSERT( ( logs == 3 ) && ( old.as< int >() == 1 ) );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_diagnostics( info );
      check_handlers( info );
      const auto c = connection::create( info );
      c->execute( "SET client_min_messages = notice" );
      check_collection( *c );
      check_exceptions( *c );
      check_operations( *c );
      check_receiver_restoration( *c );
      check_retained_result( info );
      check_pool( info );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
