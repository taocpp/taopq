// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using internal::expect;

   struct interrupted
   {};

   auto interrupt( socket_interest, std::optional< std::chrono::milliseconds > ) -> poll::status
   {
      throw interrupted{};
   }

   void check_synchronous( connection_pool& pool )
   {
      int invalidations = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.invalidated = [ & ]( const connection& c ) {
         TEST_ASSERT( !c.is_open() );
         ++invalidations;
      };
      pool.set_log_handler( logger );
      const auto check = [ & ]( const auto& setup ) {
         invalidations = 0;
         {
            const auto c = pool.connection();
            const auto operation = setup( *c );
            c->set_poll_callback( interrupt );
            expect< interrupted >( operation );
            TEST_ASSERT( !c->is_open() && ( c->status() == connection_status::bad ) );
            TEST_ASSERT( !c->is_idle() && ( c->transaction_status() == transaction_status::unknown ) );
         }
         TEST_ASSERT( ( pool.statistics().idle == 0 ) && ( invalidations == 1 ) );
      };

      check( []( connection& c ) { return [ & ] { c.execute( "SELECT 42" ); }; } );
      check( []( connection& c ) { return [ tr = c.direct() ] { tr->execute( "SELECT 42" ); }; } );
      check( []( connection& c ) { return [ tr = c.transaction() ] { tr->execute( "SELECT 42" ); }; } );
      check( []( connection& c ) { return [ tr = c.transaction()->subtransaction() ] { tr->execute( "SELECT 42" ); }; } );
      check( []( connection& c ) { return [ & ] { c.prepare( "answer", "SELECT 42" ); }; } );
      check( []( connection& c ) { return [ &, id = c.prepare( "answer", "SELECT 42" ) ] { return c.describe( id ); }; } );
      check( []( connection& c ) { return [ &, id = c.prepare( "answer", "SELECT 42" ) ] { c.deallocate( id ); }; } );

      invalidations = 0;
      pool.set_poll_callback( interrupt );
      expect< interrupted >( [ & ] { pool.execute( "SELECT 42" ); } );
      TEST_ASSERT( ( pool.statistics().idle == 0 ) && ( invalidations == 1 ) );
      pool.reset_poll_callback();
      pool.reset_log_handler();
   }

   void check_pending( transaction& tr )
   {
      expect< std::logic_error >( [ & ] { tr.commit(); } );
      expect< std::logic_error >( [ & ] { tr.rollback(); } );
   }

   void check_status( connection& c )
   {
      TEST_ASSERT( c.is_open() && ( c.status() == connection_status::ok ) );
      TEST_ASSERT( c.is_idle() && !c.is_busy() && ( c.pipeline_status() == pipeline_status::off ) );
      {
         const auto tr = c.direct();
         TEST_ASSERT( c.is_idle() );
         expect< std::logic_error >( [ & ] { return c.transaction(); } );
         tr->send( "SELECT 42" );
         TEST_ASSERT( c.is_busy() && ( c.transaction_status() == transaction_status::active ) );
         // Buffer the result without retrieving it. Socket readiness alone is insufficient.
         while( c.is_busy() ) {
            const auto status = c.poll_callback()( { .socket = c.socket(), .read = true, .write = !c.try_flush() }, std::chrono::seconds( 5 ) );
            if( status == poll::status::readable ) {
               c.consume_input();
            }
            else if( status == poll::status::timeout ) {
               TEST_FAILED;
            }
         }
         TEST_ASSERT( c.is_open() && !c.is_idle() && !c.is_busy() );
         TEST_ASSERT( c.transaction_status() == transaction_status::active );
         check_pending( *tr );
         TEST_ASSERT( tr->get_result().as< int >() == 42 );
         TEST_ASSERT( c.is_idle() );
      }
      {
         const auto tr = c.transaction();
         TEST_ASSERT( !c.is_idle() && !c.is_busy() && ( c.transaction_status() == transaction_status::in_transaction ) );
         const auto child = tr->subtransaction();
         expect< division_by_zero >( [ & ] { child->execute( "SELECT 1/0" ); } );
         TEST_ASSERT( c.is_open() && !c.is_idle() && !c.is_busy() && ( c.transaction_status() == transaction_status::error ) );
         child->rollback();
         TEST_ASSERT( c.transaction_status() == transaction_status::in_transaction );
         TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
         tr->commit();
      }
      {
         const auto pl = c.pipeline();
         TEST_ASSERT( c.is_idle() && ( c.pipeline_status() == pipeline_status::on ) );
         pl->send( "SELECT 1/0" );
         pl->send( "SELECT 42" );
         pl->sync();
         expect< division_by_zero >( [ & ] { return pl->get_result(); } );
         TEST_ASSERT( c.is_open() && ( c.pipeline_status() == pipeline_status::aborted ) );
         TEST_ASSERT( pl->get_result().status() == result_status::pipeline_aborted );
         pl->consume_sync();
         TEST_ASSERT( c.pipeline_status() == pipeline_status::on );
         pl->finish();
         TEST_ASSERT( c.is_idle() && ( c.pipeline_status() == pipeline_status::off ) );
      }
   }

   void check_direct( connection& c )
   {
      {
         const auto tr = c.direct();
         tr->send( "SELECT 42" );
         c.set_poll_callback( interrupt );
         expect< interrupted >( [ & ] { return tr->get_result(); } );
         c.reset_poll_callback();
         check_pending( *tr );
         expect< std::logic_error >( [ & ] { tr->execute( "SELECT 0" ); } );
         expect< std::logic_error >( [ & ] { c.prepare( "busy", "SELECT 0" ); } );
         TEST_ASSERT( tr->get_result().as< int >() == 42 );
         tr->commit();
      }
      {
         const auto tr = c.direct();
         tr->send( "SELECT 1/0" );
         expect< division_by_zero >( [ & ] { return tr->get_result(); } );
         tr->rollback();
      }
      expect< division_by_zero >( [ & ] { c.execute( "SELECT 1/0" ); } );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );

      {
         // The direct transaction does not own the connection's prepare response.
         auto tr = c.direct();
         c.set_poll_callback( [ &, poll = c.poll_callback() ]( auto interest, auto timeout ) {
            tr.reset();
            return poll( interest, timeout );
         } );
         const auto id = c.prepare( "independent", "SELECT 42" );
         c.reset_poll_callback();
         TEST_ASSERT( !tr && ( c.execute( id ).as< int >() == 42 ) );
         c.deallocate( id );
      }
      c.execute( "BEGIN" );
      expect< division_by_zero >( [ & ] { c.execute( "SELECT 1/0" ); } );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      c.execute( "ROLLBACK" );
      TEST_ASSERT( c.is_idle() );
   }

   void check_abandonment( connection_pool& pool )
   {
      for( const int rows : { 0, 1, 2 } ) {
         const auto c = pool.connection();
         {
            const auto tr = c->direct();
            tr->send( "SELECT generate_series(1, 4)" );
            if( rows != 0 ) {
               if( rows == 1 ) {
                  tr->set_single_row_mode();
               }
               else {
                  tr->set_chunk_mode( { .rows_per_chunk = rows } );
               }
               TEST_ASSERT( tr->get_result().size() == static_cast< std::size_t >( rows ) );
            }
            check_pending( *tr );
            c->set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
         }
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( pool.statistics().idle == 0 );
      const auto c = pool.connection();
      c->direct()->send( "SELECT 42" );
      TEST_ASSERT( !c->is_open() );
   }

   void check_pipeline( connection& c )
   {
      const auto tr = c.direct();
      const auto pl = tr->pipeline();
      pl->send( "SELECT 42" );
      pl->sync();
      expect< std::logic_error >( [ & ] { c.execute( "SELECT 0" ); } );
      expect< std::logic_error >( [ & ] { return c.direct(); } );
      expect< std::logic_error >( [ & ] { tr->send( "SELECT 0" ); } );
      expect< std::logic_error >( [ & ] { return tr->get_result(); } );
      check_pending( *tr );
      TEST_ASSERT( pl->get_result().as< int >() == 42 );
      pl->consume_sync();
      check_pending( *tr );
      pl->finish();
      tr->rollback();
      TEST_ASSERT( c.is_idle() );
   }

   void run()
   {
      const auto pool = connection_pool::create( internal::test_database() );
      check_synchronous( *pool );
      check_status( *pool->connection() );
      check_direct( *pool->connection() );
      check_abandonment( *pool );
      check_pipeline( *pool->connection() );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
