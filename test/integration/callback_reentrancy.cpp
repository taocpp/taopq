// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   void rejected( const auto& operation )
   {
      try {
         (void)operation();
      }
      catch( const std::logic_error& ) {
         return;
      }
      TEST_FAILED;
   }

   void check_submission( connection& c )
   {
      c.execute( "CREATE TEMP TABLE callback_test ( id INT )" );
      const auto tr = c.transaction();
      const auto logger = std::make_shared< tao::pq::log >();
      bool observed = false;
      logger->connection.send_query.before = [ & ]( const connection& source, std::string_view sql, const auto&... ) {
         if( sql.starts_with( "INSERT" ) ) {
            TEST_ASSERT( source.transaction_status() == transaction_status::in_transaction );
            rejected( [ & ] { tr->rollback(); } );
            rejected( [ & ] { tr->commit(); } );
            rejected( [ & ] { return tr->subtransaction(); } );
            rejected( [ & ] { return tr->pipeline(); } );
            rejected( [ & ] { tr->execute( "SELECT 1" ); } );
            rejected( [ & ] { tr->send( "SELECT 1" ); } );
            rejected( [ & ] { return tr->get_result(); } );
            rejected( [ & ] { return large_object::create( tr ); } );
            rejected( [ & ] { const table_reader reader( tr, "COPY (SELECT 1) TO STDOUT" ); } );
            rejected( [ & ] { const table_writer writer( tr, "COPY callback_test FROM STDIN" ); } );
            observed = true;
            tr->rollback();  // Logging suppresses this failure.
         }
      };
      c.set_log_handler( logger );
      tr->execute( "INSERT INTO callback_test VALUES (1)" );
      c.reset_log_handler();
      TEST_ASSERT( observed );
      TEST_ASSERT( tr->execute( "SELECT * FROM callback_test" ).as< int >() == 1 );
      tr->rollback();
      TEST_ASSERT( c.execute( "SELECT * FROM callback_test" ).empty() );
   }

   void check_protocol( connection& c )
   {
      TEST_ASSERT( c.is_open() );
      TEST_ASSERT( c.socket() >= 0 );
      TEST_ASSERT( c.server_version() > 0 );
      rejected( [ & ] { return c.is_busy(); } );
      rejected( [ & ] { return c.try_flush(); } );
      rejected( [ & ] { c.consume_input(); } );
      rejected( [ & ] { c.read_and_dispatch_notifications(); } );
      rejected( [ & ] { c.dispatch_notifications(); } );
      rejected( [ & ] { return c.make_cancel_handle(); } );
      rejected( [ & ] { return c.prepare( "nested", "SELECT 1" ); } );
      rejected( [ & ] { return c.describe( "nested" ); } );
      rejected( [ & ] { return c.describe_start( "nested" ); } );
      rejected( [ & ] { c.deallocate( "nested" ); } );
      rejected( [ & ] { c.enter_pipeline_mode(); } );
      rejected( [ & ] { c.exit_pipeline_mode(); } );
      rejected( [ & ] { c.send_flush_request(); } );
      rejected( [ & ] { c.pipeline_sync(); } );
      rejected( [ & ] { return c.transaction(); } );
      rejected( [ & ] { return c.direct(); } );
      rejected( [ & ] { return c.execute( "SELECT 1" ); } );
   }

   void check_polling( connection& c, connection& other )
   {
      static_assert( noexcept( c.poll_callback() ) );
      static_assert( !noexcept( c.set_poll_callback( {} ) ) );
      static_assert( !noexcept( c.reset_poll_callback() ) );
      const auto original = c.poll_callback();
      int calls = 0;
      c.set_poll_callback( [ &, count = 0 ]( int fd, bool write, int timeout ) mutable {
         ++count;
         TEST_ASSERT( ++calls == count );
         rejected( [ & ] { c.reset_poll_callback(); } );
         rejected( [ & ] { c.set_poll_callback( {} ); } );
         rejected( [ & ] { c.set_poll_callback( nullptr ); } );
         rejected( [ & ] { c.set_poll_callback( original ); } );
         if( count == 1 ) {
            check_protocol( c );
            TEST_ASSERT( other.execute( "SELECT 42" ).as< int >() == 42 );
            return poll::status::again;
         }
         return original( fd, write, timeout );
      } );
      TEST_ASSERT( c.execute( "SELECT 1" ).as< int >() == 1 );
      TEST_ASSERT( calls >= 2 );

      const auto tr = c.transaction();
      c.set_poll_callback( [ & ]( int, bool, int ) -> poll::status {
         rejected( [ & ] { tr->rollback(); } );
         c.reset_poll_callback();
         TEST_FAILED;
      } );
      tr->send( "SELECT 1" );
      rejected( [ & ] { return tr->get_result(); } );
      c.reset_poll_callback();
      tr->rollback();
      TEST_ASSERT( c.is_idle() );
   }

   void check_logging( connection& c )
   {
      const auto logger = std::make_shared< tao::pq::log >();
      bool checked = false;
      logger->connection.flush.before = [ & ]( const auto& ) {
         check_protocol( c );
         c.reset_poll_callback();
         checked = true;
      };
      c.set_log_handler( logger );
      TEST_ASSERT( c.try_flush() );
      TEST_ASSERT( checked );
      c.reset_log_handler();

      const auto tr = c.transaction();
      checked = false;
      logger->large_object.create.before = [ & ]( const auto&, oid ) {
         rejected( [ & ] { tr->commit(); } );
         checked = true;
      };
      c.set_log_handler( logger );
      TEST_ASSERT( large_object::create( tr ) != oid::invalid );
      c.reset_log_handler();
      TEST_ASSERT( checked );
      tr->rollback();
   }

   struct parameter_callback
   {
      std::function< void() > callback;

      [[nodiscard]] auto to_taopq() const -> int
      {
         callback();
         return 42;
      }
   };

   void check_conversion( connection& c )
   {
      const auto tr = c.transaction();
      const parameter_callback value{ [ & ] {
         rejected( [ & ] { tr->commit(); } );
         rejected( [ & ] { tr->rollback(); } );
         rejected( [ & ] { c.consume_input(); } );
      } };
      TEST_ASSERT( tr->execute( "SELECT $1::int", value ).as< int >() == 42 );
      const parameter< 1 > params( 1 );
      tr->send( "SELECT $1::int + $2::int", params, value );
      TEST_ASSERT( tr->get_result().as< int >() == 43 );
      rejected( [ & ] { tr->send( "SELECT $1::int", parameter_callback{ [ & ] { tr->commit(); } } ); } );
      TEST_ASSERT( tr->execute( "SELECT 1" ).as< int >() == 1 );

      table_writer writer( tr, "COPY callback_test FROM STDIN" );
      writer.insert( value );
      TEST_ASSERT( writer.commit() == 1 );
      tr->rollback();
      TEST_ASSERT( c.is_idle() );
   }

   void check_submission_lifetime( connection& c )
   {
      auto tr = c.transaction();
      const parameter_callback value{ [ & ] { tr.reset(); } };
      {
         const auto current = tr;
         current->send( "INSERT INTO callback_test VALUES ($1)", value );
         TEST_ASSERT( !tr && ( current->get_result().rows_affected() == 1 ) );
      }
      TEST_ASSERT( c.is_idle() && c.execute( "SELECT * FROM callback_test" ).empty() );
   }

   void check_pipeline( connection& c )
   {
      const auto pl = c.pipeline();
      const auto logger = std::make_shared< tao::pq::log >();
      bool checked = false;
      logger->connection.pipeline_sync.before = [ & ]( const auto& ) {
         rejected( [ & ] { pl->sync(); } );
         rejected( [ & ] { pl->send_flush_request(); } );
         rejected( [ & ] { pl->finish(); } );
         rejected( [ & ] { pl->consume_sync(); } );
         rejected( [ & ] { pl->set_single_row_mode(); } );
         rejected( [ & ] { pl->set_chunk_mode( { .rows_per_chunk = 1 } ); } );
         checked = true;
      };
      c.set_log_handler( logger );
      pl->send( "SELECT 42" );
      pl->sync();
      TEST_ASSERT( checked );
      checked = false;
      c.pipeline_sync();
      TEST_ASSERT( checked );
      TEST_ASSERT( pl->get_result().as< int >() == 42 );
      pl->consume_sync();
      pl->consume_sync();
      pl->finish();
      c.reset_log_handler();
      TEST_ASSERT( !pl->connection() && c.is_idle() );
      TEST_ASSERT( c.pipeline_status() == pipeline_status::off );
   }

   void check_child_lifetime( connection& c )
   {
      auto parent = c.transaction();
      const std::weak_ptr weak_parent = parent;
      std::string events;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         if( sql.starts_with( "SAVEPOINT" ) ) {
            TEST_ASSERT( !weak_parent.expired() );
            events += 'S';
         }
         else if( sql.starts_with( "RELEASE" ) ) {
            TEST_ASSERT( !weak_parent.expired() );
            events += 'R';
         }
         else {
            TEST_ASSERT( sql == "ROLLBACK TRANSACTION" );
            events += 'B';
         }
      };
      c.set_log_handler( logger );
      const auto child = parent->subtransaction();
      parent.reset();
      TEST_ASSERT( !weak_parent.expired() );
      child->commit();
      c.reset_log_handler();
      TEST_ASSERT( !child->connection() && weak_parent.expired() && ( events == "SRB" ) );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_unrelated_cleanup( connection_pool& pool )
   {
      {
         const auto c = pool.connection();
         auto tr = c->transaction();
         const auto logger = std::make_shared< tao::pq::log >();
         bool failed = false;
         logger->connection.consume_input.before = [ & ]( const auto& ) { tr.reset(); };
         logger->transaction.destructor_rollback_failed = [ & ]( const auto& ) {
            rejected( [ & ] { return c->direct(); } );
            failed = true;
         };
         c->set_log_handler( logger );
         // This connection operation does not own the unrelated transaction.
         try {
            c->consume_input();
            TEST_FAILED;
         }
         catch( const connection_error& ) {
            TEST_ASSERT( failed && !c->is_open() );
         }
      }
      TEST_ASSERT( pool.empty() );
   }

   void check_pipeline_cleanup( connection_pool& pool )
   {
      for( const bool finish : { false, true } ) {
         const auto c = pool.connection();
         auto tr = c->transaction();
         auto pl = tr->pipeline();
         const std::weak_ptr weak = tr;
         tr.reset();
         TEST_ASSERT( !weak.expired() );

         int abandoned = 0;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
         logger->transaction.destructor_rollback_failed = []( const auto& ) { TEST_FAILED; };
         logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
         c->set_log_handler( logger );
         c->set_poll_callback( []( int, bool, int ) -> poll::status { TEST_FAILED; } );
         if( finish ) {
            pl->finish();
         }
         else {
            pl.reset();
         }
         TEST_ASSERT( weak.expired() && !c->is_open() && ( abandoned == 1 ) );
      }
      TEST_ASSERT( pool.empty() && ( pool.borrowed() == 0 ) );
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto c = connection::create( info );
      check_submission( *c );
      check_logging( *c );
      check_polling( *c, *connection::create( info ) );
      check_conversion( *c );
      check_submission_lifetime( *c );
      check_pipeline( *c );
      check_child_lifetime( *c );
      const auto pool = connection_pool::create( info );
      check_unrelated_cleanup( *pool );
      check_pipeline_cleanup( *pool );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
