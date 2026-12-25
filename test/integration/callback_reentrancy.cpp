// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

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
      rejected( [ & ] { c.deallocate( "nested" ); } );
      rejected( [ & ] { c.enter_pipeline_mode(); } );
      rejected( [ & ] { c.exit_pipeline_mode(); } );
      rejected( [ & ] { c.send_flush_request(); } );
      rejected( [ & ] { c.pipeline_sync(); } );
      rejected( [ & ] { return c.transaction(); } );
      rejected( [ & ] { return c.direct(); } );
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
         c.reset_log_handler();
         checked = true;
      };
      c.set_log_handler( logger );
      TEST_ASSERT( c.try_flush() );
      TEST_ASSERT( checked && !c.log_handler() );

      auto tr = c.transaction();
      const std::weak_ptr weak = tr;
      logger->large_object.create.before = [ & ]( const auto&, oid ) {
         rejected( [ & ] { tr->commit(); } );
         tr.reset();
         TEST_ASSERT( !weak.expired() );
      };
      c.set_log_handler( logger );
      TEST_ASSERT( large_object::create( tr ) != oid::invalid );
      c.reset_log_handler();
      TEST_ASSERT( weak.expired() && c.is_idle() );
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
      auto tr = c.transaction();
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

      tr = c.transaction();
      const std::weak_ptr weak = tr;
      const parameter_callback release{ [ & ] {
         tr.reset();
         TEST_ASSERT( !weak.expired() );
      } };
      TEST_ASSERT( tr->execute( "SELECT $1::int", release ).as< int >() == 42 );
      TEST_ASSERT( weak.expired() && c.is_idle() );
   }

   void check_pipeline( connection& c )
   {
      auto pl = c.pipeline();
      const auto logger = std::make_shared< tao::pq::log >();
      bool checked = false;
      logger->connection.pipeline_sync.before = [ & ]( const auto& ) {
         rejected( [ & ] { pl->sync(); } );
         rejected( [ & ] { pl->send_flush_request(); } );
         rejected( [ & ] { pl->finish(); } );
         rejected( [ & ] { pl->consume_sync(); } );
         rejected( [ & ] { pl->set_single_row_mode(); } );
         rejected( [ & ] { pl->set_chunk_mode( 1 ); } );
         checked = true;
      };
      const std::weak_ptr weak = pl;
      logger->connection.exit_pipeline_mode.before = [ & ]( const auto& ) {
         pl.reset();
         TEST_ASSERT( !weak.expired() );
      };
      c.set_log_handler( logger );
      pl->send( "SELECT 42" );
      pl->sync();
      TEST_ASSERT( checked );
      TEST_ASSERT( pl->get_result().as< int >() == 42 );
      pl->consume_sync();
      pl->finish();
      c.reset_log_handler();
      TEST_ASSERT( weak.expired() && c.is_idle() );
      TEST_ASSERT( c.pipeline_status() == pipeline_status::off );
   }

   void check_child_lifetime( connection& c )
   {
      auto parent = c.transaction();
      const std::weak_ptr weak_parent = parent;
      std::shared_ptr< transaction > child;
      std::string events;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         if( sql.starts_with( "SAVEPOINT" ) ) {
            parent.reset();
            TEST_ASSERT( !weak_parent.expired() );
            events += 'S';
         }
         else if( sql.starts_with( "RELEASE" ) ) {
            child.reset();
            TEST_ASSERT( !weak_parent.expired() );
            events += 'R';
         }
         else {
            TEST_ASSERT( sql == "ROLLBACK TRANSACTION" );
            events += 'B';
         }
      };
      c.set_log_handler( logger );
      child = parent->subtransaction();
      TEST_ASSERT( !parent && !weak_parent.expired() );
      child->commit();
      c.reset_log_handler();
      TEST_ASSERT( !child && weak_parent.expired() && events == "SRB" );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_lifetimes( connection_pool& pool )
   {
      {
         auto c = pool.connection();
         const std::weak_ptr weak = c;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.flush.before = [ & ]( const auto& source ) {
            c.reset();
            TEST_ASSERT( !weak.expired() && pool.borrowed() == 1 );
            TEST_ASSERT( source.is_idle() );
         };
         c->set_log_handler( logger );
         TEST_ASSERT( c->try_flush() );
         TEST_ASSERT( weak.expired() && pool.borrowed() == 0 );
      }
      {
         const auto c = pool.connection();
         auto tr = c->transaction();
         const std::weak_ptr weak = tr;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
            if( sql.starts_with( "SELECT" ) ) {
               tr.reset();
               TEST_ASSERT( !weak.expired() );
            }
         };
         c->set_log_handler( logger );
         TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
         TEST_ASSERT( weak.expired() && c->is_idle() );
      }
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
      for( const bool via_connection : { false, true } ) {
         const auto c = pool.connection();
         auto pl = c->pipeline();
         const std::weak_ptr weak = pl;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.pipeline_sync.before = [ & ]( const auto& ) {
            pl.reset();
            TEST_ASSERT( !weak.expired() );
         };
         c->set_log_handler( logger );
         if( via_connection ) {
            c->pipeline_sync();
         }
         else {
            pl->sync();
         }
         // The last owner released a pipeline with an unread synchronization marker.
         TEST_ASSERT( weak.expired() && !c->is_open() );
      }
      TEST_ASSERT( pool.empty() );
   }

   void check_abandonment( connection_pool& pool, const auto& operation, const bool nested = false )
   {
      auto c = pool.connection();
      auto parent = nested ? internal::complete_attempt( c->transaction_start() ) : nullptr;
      auto tr = parent ? parent->subtransaction() : c->transaction();
      const std::weak_ptr weak = tr;
      int abandoned = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
      logger->transaction.destructor_rollback_failed = []( const auto& ) { TEST_FAILED; };
      logger->connection.send_query.before = []( const auto&, std::string_view sql, const auto&... ) {
         TEST_ASSERT( !sql.starts_with( "ROLLBACK" ) );
      };
      c->set_log_handler( logger );
      c->set_poll_callback( []( int, bool, int ) -> poll::status { TEST_FAILED; } );
      operation( tr, *logger );
      TEST_ASSERT( weak.expired() && !c->is_open() && abandoned == 1 );
      parent.reset();
      TEST_ASSERT( abandoned == 1 );
      c.reset();
      TEST_ASSERT( pool.empty() && pool.borrowed() == 0 );
   }

   void check_nonblocking_cleanup( connection_pool& pool, connection& other )
   {
      const auto blocker = other.transaction();
      check_abandonment( pool, [ & ]( auto& tr, auto& logger ) {
         const auto pid = tr->connection()->backend_pid();
         blocker->execute( "SELECT pg_advisory_xact_lock(17422, $1::integer)", pid );
         const std::weak_ptr weak = tr;
         logger.connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
            TEST_ASSERT( sql.starts_with( "SELECT" ) );
            rejected( [ & ] { tr->send( "SELECT 0" ); } );
            tr.reset();
            TEST_ASSERT( !weak.expired() );
         };
         tr->send( "SELECT pg_advisory_xact_lock(17422, $1::integer)", pid );
      } );
      blocker->rollback();

      for( const bool single : { false, true } ) {
         check_abandonment( pool, [ single ]( auto& tr, auto& logger ) {
            tr->send( "SELECT 42" );
            if( single ) {
               logger.connection.set_single_row_mode.before = [ & ]( const auto& ) { tr.reset(); };
               tr->set_single_row_mode();
            }
            else {
               logger.connection.set_chunk_mode.before = [ & ]( const auto&, int ) { tr.reset(); };
               tr->set_chunk_mode( 2 );
            }
         } );
      }
      for( const bool nested : { false, true } ) {
         check_abandonment( pool, []( auto& tr, auto& ) { tr->send( "SELECT $1::int", parameter_callback{ [ & ] { tr.reset(); } } ); }, nested );
      }
      for( const bool copy : { false, true } ) {
         check_abandonment( pool, [ copy ]( auto& tr, auto& ) {
            const parameter_callback value{ [ & ] {
               tr.reset();
               throw std::invalid_argument( "conversion failed" );
            } };
            try {
               if( copy ) {
                  (void)table_reader::start( tr, "COPY (SELECT $1::int) TO STDOUT", value );
               }
               else {
                  tr->send( "SELECT $1::int", value );
               }
               TEST_FAILED;
            }
            catch( const std::invalid_argument& e ) {
               TEST_ASSERT( std::string_view( e.what() ) == "conversion failed" );
            }
         } );
      }
      for( const bool finish : { false, true } ) {
         check_abandonment( pool, [ finish ]( auto& tr, auto& logger ) {
            logger.connection.enter_pipeline_mode.before = [ & ]( const auto& ) { tr.reset(); };
            const auto pl = tr->pipeline();
            if( finish ) {
               pl->finish();
            }
         } );
      }
      {
         const auto c = pool.connection();
         {
            const auto tr = c->transaction();
            tr->send( "SELECT 42" );
            TEST_ASSERT( tr->get_result().as< int >() == 42 );
         }
         TEST_ASSERT( c->is_idle() );
      }
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto c = connection::create( info );
      check_submission( *c );
      check_logging( *c );
      check_polling( *c, *connection::create( info ) );
      check_conversion( *c );
      check_pipeline( *c );
      check_child_lifetime( *c );
      check_lifetimes( *connection_pool::create( info ) );
      check_nonblocking_cleanup( *connection_pool::create( info ), *c );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
