// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/connection_parameters.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <new>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <tao/pq/connection_pool.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/parameter_traits_array.hpp>
#include <tao/pq/parameter_traits_pair.hpp>
#include <tao/pq/pipeline.hpp>
#include <tao/pq/placeholder.hpp>
#include <tao/pq/prepared.hpp>
#include <tao/pq/result_traits_array.hpp>
#include <tao/pq/transaction.hpp>

namespace
{
   thread_local int allocations_before_failure = -1;

   void check_allocation()
   {
      if( allocations_before_failure == 0 ) {
         allocations_before_failure = -1;
         throw std::bad_alloc();
      }
      if( allocations_before_failure > 0 ) {
         --allocations_before_failure;
      }
   }

   void check_notice_allocation( tao::pq::connection& c )
   {
      c.execute( "SET client_min_messages = notice" );
      const auto tr = c.direct();
      int calls = 0;
      c.set_notice_handler( [ & ]( const tao::pq::notice& ) {
         allocations_before_failure = -1;
         ++calls;
      } );
      // Fail each allocation while copying the transient libpq diagnostics.
      for( int i = 0;; ++i ) {
         tr->send( "DO $$ BEGIN RAISE NOTICE 'notice with a long primary message'; END $$" );
         allocations_before_failure = i;
         const auto result = tr->get_result();
         allocations_before_failure = -1;
         TEST_ASSERT( result.command_tag() == "DO" );
         const auto failure = c.take_notice_exception();
         if( !failure ) {
            TEST_ASSERT( ( i > 0 ) && ( calls == 1 ) );
            break;
         }
         TEST_ASSERT( calls == 0 );
         try {
            std::rethrow_exception( failure );
         }
         catch( const std::bad_alloc& ) {
         }
      }
      c.reset_notice_handler();
   }

   void check_handler_restoration( tao::pq::connection& c )
   {
      const std::string channel( 63, 'x' );
      c.set_notice_handler( []( const auto& ) {} );
      c.set_notification_handler( []( const auto& ) {} );
      const auto notice = c.notice_handler();
      const auto notification = c.notification_handler();
      c.reset_notice_handler();
      c.reset_notification_handler();
      c.set_notification_handler( channel, []( const auto& ) {} );

      allocations_before_failure = 0;
      c.set_notice_handler( notice );
      c.set_notification_handler( notification );
      c.set_notification_handler( channel, notification );
      allocations_before_failure = -1;
      TEST_ASSERT( c.notice_handler() == notice );
      TEST_ASSERT( c.notification_handler() == notification );
      TEST_ASSERT( c.notification_handler( channel ) == notification );

      c.reset_notification_handler( channel );
      allocations_before_failure = 0;
      tao::pq::internal::expect< std::bad_alloc >( [ & ] { c.set_notification_handler( channel, notification ); } );
      TEST_ASSERT( !c.notification_handler( channel ) );
      TEST_ASSERT( c.notification_handler() == notification );
   }

   void check_connection_parameters( const std::string& info )
   {
      auto params = tao::pq::internal::test_parameters( info );
      params.add( "application_name", "original" );
      const auto count = params.size();
      const std::string replacement( 40, 'x' );
      for( int i = 0;; ++i ) {
         allocations_before_failure = i;
         try {
            params.add( "application_name", replacement );
            allocations_before_failure = -1;
            break;
         }
         catch( const std::bad_alloc& ) {
            TEST_ASSERT( allocations_before_failure == -1 );
            TEST_ASSERT( params.size() == count );
            TEST_ASSERT( tao::pq::connection::create( params )->execute( "SHOW application_name" ).as< std::string >() == "original" );
         }
      }

      auto assigned = tao::pq::internal::test_parameters( info );
      assigned.add( "application_name", "unchanged" );
      for( int i = 0;; ++i ) {
         allocations_before_failure = i;
         try {
            assigned = params;
            allocations_before_failure = -1;
            break;
         }
         catch( const std::bad_alloc& ) {
            TEST_ASSERT( allocations_before_failure == -1 );
            TEST_ASSERT( assigned.size() == count );
            TEST_ASSERT( tao::pq::connection::create( assigned )->execute( "SHOW application_name" ).as< std::string >() == "unchanged" );
         }
      }

      const auto pool = tao::pq::connection_pool::create( assigned, { .max_connections = 1 } );
      // Include attempt storage, parameter conversion and ownership transfer
      // after libpq has established the connection.
      for( int i = 0;; ++i ) {
         allocations_before_failure = i;
         try {
            const auto c = tao::pq::internal::complete_attempt( pool->connection_start() );
            allocations_before_failure = -1;
            c->discard_on_return();
            break;
         }
         catch( const std::bad_alloc& ) {
            TEST_ASSERT( allocations_before_failure == -1 );
            TEST_ASSERT( pool->statistics().total() == 0 );
         }
      }
      for( int i = 0;; ++i ) {
         allocations_before_failure = i;
         try {
            const auto c = pool->connection();
            allocations_before_failure = -1;
            TEST_ASSERT( c->execute( "SHOW application_name" ).as< std::string >() == replacement );
            break;
         }
         catch( const std::bad_alloc& ) {
            TEST_ASSERT( allocations_before_failure == -1 );
            TEST_ASSERT( pool->statistics().total() == 0 );
         }
      }
   }

   void check_checkout_allocation( const std::string& info )
   {
      const auto pool = tao::pq::connection_pool::create( info, { .max_connections = 1 } );
      const auto pid = pool->connection()->backend_pid();
      // Copying this callback into the checkout snapshot requires an allocation.
      pool->set_poll_callback( [ text = std::string( 256, 'x' ) ]( auto, auto ) -> tao::pq::poll::status {
         (void)text;
         TEST_FAILED;
      } );
      const auto poll_checkout = [ & ] {
         auto attempt = pool->connection_start();
         return attempt.poll();
      };
      for( const bool async : { false, true } ) {
         for( int i = 0;; ++i ) {
            allocations_before_failure = i;
            try {
               const auto c = async ? poll_checkout() : pool->connection();
               allocations_before_failure = -1;
               TEST_ASSERT( ( i > 0 ) && c && ( c->backend_pid() == pid ) );
               break;
            }
            catch( const std::bad_alloc& ) {
               TEST_ASSERT( allocations_before_failure == -1 );
               const auto counts = pool->statistics();
               TEST_ASSERT( ( counts.idle == 1 ) && ( counts.total() == 1 ) );
            }
         }
      }
   }

   void check_reset_allocation( const std::string& info )
   {
      for( const bool async : { false, true } ) {
         const auto pool = tao::pq::connection_pool::create( info, { .max_connections = 1, .reset = tao::pq::session_reset::discard_all } );
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection_pool.reset.before = []( const auto&, const auto& ) {
            // Fail the allocation of the direct transaction for DISCARD ALL.
            allocations_before_failure = 0;
         };
         int failures = 0;
         logger->connection_pool.reset_failed = [ & ]( const auto& p ) {
            TEST_ASSERT( std::current_exception() && ( p.statistics().total() == 0 ) );
            ++failures;
         };
         logger->connection_pool.reset_abandoned = []( const auto& ) { TEST_FAILED; };
         pool->set_log_handler( logger );
         pool->connection().reset();
         try {
            if( async ) {
               (void)pool->connection_start();
            }
            else {
               (void)pool->connection();
            }
            TEST_FAILED;
         }
         catch( const std::bad_alloc& ) {
            TEST_ASSERT( allocations_before_failure == -1 );
            TEST_ASSERT( pool->statistics().total() == 0 );
         }
         TEST_ASSERT( ( failures == 1 ) && pool->connection()->is_idle() );
      }
   }

   void check_parameter_allocation( tao::pq::connection& c )
   {
      // Empty appends and self-assignment must not allocate.
      tao::pq::parameter original( 42 );
      const tao::pq::parameter empty;
      auto filtered = std::views::iota( 0, 1 ) | std::views::filter( []( int ) { return false; } );
      allocations_before_failure = 0;
      original.bind( empty );
      original.bind_range( std::views::empty< int > );
      original.bind_range( filtered );
      const auto no_sql = original.bind_placeholders( empty, empty );
      original.reset( original );
      allocations_before_failure = -1;
      TEST_ASSERT( no_sql.empty() && ( original.size() == 1 ) );
      TEST_ASSERT( c.execute( "SELECT $1::int", original ).as< int >() == 42 );

      // Reusing a bound value isolates array growth from conversion allocations.
      // Five doubling vectors need about 11 allocations each. Leave room for allocator differences.
      constexpr std::size_t bindings_to_append = 1024;
      tao::pq::parameter many;
      allocations_before_failure = 100;
      for( std::size_t i = 0; i < bindings_to_append; ++i ) {
         many.bind( original );
      }
      allocations_before_failure = -1;
      TEST_ASSERT( many.size() == bindings_to_append );

      const auto check_copy = [ & ]( auto& destination, const auto& assign ) {
         for( int i = 0;; ++i ) {
            allocations_before_failure = i;
            try {
               assign();
               allocations_before_failure = -1;
               TEST_ASSERT( c.execute( "SELECT $1::int", destination ).template as< int >() == 42 );
               break;
            }
            catch( const std::bad_alloc& ) {
               TEST_ASSERT( allocations_before_failure == -1 );
               TEST_ASSERT( c.execute( "SELECT $1::int", destination ).template as< int >() == 7 );
            }
         }
         TEST_ASSERT( c.execute( "SELECT $1::int", original ).as< int >() == 42 );
      };
      tao::pq::parameter assigned( 7 );
      check_copy( assigned, [ & ] { assigned = original; } );
      tao::pq::parameter replacement( 7 );
      check_copy( replacement, [ & ] { replacement.reset( std::move( original ) ); } );

      const auto check_append = [ & ]( const auto& append ) {
         for( int i = 0;; ++i ) {
            // A failed append can retain capacity. Give each attempt and the reference
            // bind the same fresh storage, without depending on how a copy reserves space.
            tao::pq::parameter params( 42 );
            allocations_before_failure = i;
            try {
               append( params );
               allocations_before_failure = -1;
               return std::pair( std::move( params ), i );
            }
            catch( const std::bad_alloc& ) {
               TEST_ASSERT( ( allocations_before_failure == -1 ) && ( params.size() == 1 ) );
               TEST_ASSERT( c.execute( "SELECT $1::int", params ).as< int >() == 42 );
               params.bind( 7 );
               TEST_ASSERT( c.execute( "SELECT $1::int + $2::int", params ).as< int >() == 49 );
            }
         }
      };

      // A sized range should allocate no more than one equivalent variadic bind.
      tao::pq::parameter reference( 42 );
      allocations_before_failure = 100;
      reference.bind( 1, 2, 3, 4 );
      const auto budget = 100 - allocations_before_failure;
      allocations_before_failure = -1;
      const auto [ ranged, allocations ] = check_append( []( auto& params ) { params.bind_range( std::array{ 1, 2, 3, 4 } ); } );
      TEST_ASSERT( ( allocations <= budget ) && ( ranged.size() == 5 ) );

      // Exercise growth during unsized binding and allocation of the SQL after capture.
      std::string values_sql;
      const auto [ rows, row_allocations ] = check_append( [ & ]( auto& params ) {
         auto pairs = std::views::iota( 1, 9 ) | std::views::filter( []( const int n ) { return ( n % 2 ) != 0; } )
                      | std::views::transform( []( const int n ) { return std::pair( n, n + 1 ); } );
         static_assert( !std::ranges::sized_range< decltype( pairs ) > );
         values_sql = params.bind_rows( pairs );
      } );
      TEST_ASSERT( ( row_allocations > 0 ) && ( rows.size() == 9 ) );
      TEST_ASSERT( values_sql == "($2, $3), ($4, $5), ($6, $7), ($8, $9)" );
      TEST_ASSERT( c.execute( "SELECT ARRAY[" + rows.placeholders() + "]::int[]", rows ).as< std::vector< int > >() == std::vector{ 42, 1, 2, 3, 4, 5, 6, 7, 8 } );

      // Exceed the short string buffer so failures also cover placeholder formatting.
      const tao::pq::parameter more( 2, 3, 4, 5, 6, 7, 8, 9 );
      for( const bool self : { false, true } ) {
         std::string sql;
         const auto [ bound, count ] = check_append( [ & ]( auto& params ) {
            sql = self ? params.bind_placeholders( params, 3, params, 5, params, 7, params, 9 ) : params.bind_placeholders( more );
         } );
         TEST_ASSERT( ( count > 0 ) && ( bound.size() == 9 ) && ( sql == "$2, $3, $4, $5, $6, $7, $8, $9" ) );
         const auto expected = self ? std::vector{ 42, 42, 3, 42, 5, 42, 7, 42, 9 } : std::vector{ 42, 2, 3, 4, 5, 6, 7, 8, 9 };
         TEST_ASSERT( c.execute( "SELECT ARRAY[$1, " + sql + "]::int[]", bound ).as< std::vector< int > >() == expected );
      }

      const std::string text( 4096, 'x' );
      // Conversion is eager. Fail each allocation, then bind the completed
      // value and check that both elements survive destruction of the source.
      tao::pq::parameter array;
      for( int i = 0;; ++i ) {
         const std::array values{ std::string_view( text ), std::string_view( text ) };
         allocations_before_failure = i;
         try {
            array.bind( tao::pq::as_array( values ) );
            allocations_before_failure = -1;
            TEST_ASSERT( i > 0 );
            break;
         }
         catch( const std::bad_alloc& ) {
            TEST_ASSERT( ( allocations_before_failure == -1 ) && array.empty() );
         }
      }
      TEST_ASSERT( c.execute( "SELECT length(array_to_string($1::text[], ''))", array ).as< int >() == 8192 );

      for( const bool replace : { false, true } ) {
         for( int i = 0;; ++i ) {
            tao::pq::parameter params( 42 );
            allocations_before_failure = i;
            try {
               if( replace ) {
                  params.reset( 7, text );
               }
               else {
                  params.bind( 7, text );
               }
               allocations_before_failure = -1;
               TEST_ASSERT( params.size() == ( replace ? 2U : 3U ) );
               TEST_ASSERT( c.execute( replace ? "SELECT $1::int + length($2::text)" : "SELECT $1::int + $2::int + length($3::text)", params ).as< int >() == ( replace ? 4103 : 4145 ) );
               break;
            }
            catch( const std::bad_alloc& ) {
               TEST_ASSERT( allocations_before_failure == -1 );
               TEST_ASSERT( params.size() == 1 );
               TEST_ASSERT( c.execute( "SELECT $1::int", params ).as< int >() == 42 );
            }
         }
      }
   }

   void check_submission_allocation( tao::pq::connection& c )
   {
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = []( const auto&... ) { allocations_before_failure = -1; };
      c.set_log_handler( log );

      const tao::pq::parameter first( 40 );
      const tao::pq::parameter second( 2 );
      const tao::pq::parameter empty;
      const auto sql = "SELECT $1::int + $2::int";

      allocations_before_failure = 0;
      TEST_ASSERT( c.execute( sql, first, second ).as< int >() == 42 );

      // Ordinary arguments alongside a list need no separate owners.
      const auto tr = c.direct();
      allocations_before_failure = 0;
      tr->send( sql, first, 2 );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );
      std::string text( 4096, 'a' );
      const tao::pq::binary_parameter bytes( text );
      allocations_before_failure = 0;
      TEST_ASSERT( tr->execute( "SELECT length($1::text) + octet_length($2::bytea)", empty, text, bytes ).as< int >() == 8192 );
      allocations_before_failure = 0;
      TEST_ASSERT( tr->execute( "SELECT length($1::text)", empty, std::move( text ) ).as< int >() == 4096 );
      TEST_ASSERT( text.size() == 4096 );
      allocations_before_failure = 0;
      TEST_ASSERT( tr->execute( "SELECT 42", empty, empty ).as< int >() == 42 );
      allocations_before_failure = 0;
      TEST_ASSERT( tr->execute( "SELECT $1::int", first ).as< int >() == 40 );

      // Exercise the last inline position and the first heap-backed one.
      tao::pq::parameter prefix;
      prefix.bind_range( std::views::iota( 1, 16 ) );
      const auto query = []( const std::size_t n ) {
         return "SELECT ARRAY[" + tao::pq::placeholders( n ) + "]::int[]";
      };
      const auto small = query( 16 );
      const auto large = query( 17 );
      allocations_before_failure = 0;
      const auto inline_result = tr->execute( small, prefix, first ).as< std::vector< int > >();
      TEST_ASSERT( ( inline_result.size() == 16 ) && ( inline_result.back() == 40 ) );

      allocations_before_failure = 0;
      tao::pq::internal::expect< std::bad_alloc >( [ & ] { tr->send( large, prefix, first, second ); } );
      TEST_ASSERT( c.is_idle() && ( prefix.size() == 15 ) );
      allocations_before_failure = 1;
      tr->send( large, prefix, first, second );
      const auto result = tr->get_result().as< std::vector< int > >();
      TEST_ASSERT( ( result.size() == 17 ) && ( result[ 15 ] == 40 ) && ( result.back() == 2 ) );
      allocations_before_failure = 1;
      TEST_ASSERT( tr->execute( large, prefix, 40, second ).as< std::vector< int > >() == result );

      // A single list reuses its own arrays even above the inline submission limit.
      prefix.bind( first, second );
      allocations_before_failure = 0;
      TEST_ASSERT( tr->execute( large, prefix ).as< std::vector< int > >() == result );
      c.reset_log_handler();
   }

   void check_execute_allocation( tao::pq::connection_pool& pool )
   {
      const auto log = std::make_shared< tao::pq::log >();
      // Exclude checkout and result ownership from the submission budget.
      log->connection_pool.borrow = []( const auto&, const auto& ) { allocations_before_failure = 0; };
      log->connection.send_query.before = []( const auto&... ) {
         const auto remaining = std::exchange( allocations_before_failure, -1 );
         TEST_ASSERT( remaining == 0 );
      };
      pool.set_log_handler( log );
      TEST_ASSERT( pool.execute( "SELECT $1::int", 42 ).as< int >() == 42 );
      pool.reset_log_handler();

      const auto c = pool.connection();
      c->set_log_handler( log );
      allocations_before_failure = 0;
      TEST_ASSERT( c->execute( "SELECT $1::int", 42 ).as< int >() == 42 );
      c->reset_log_handler();
   }

   void check_result_allocation( tao::pq::connection& c )
   {
      // Copying this column name to prepare a diagnostic would allocate.
      const auto rows = c.execute( "SELECT $1 AS a_column_name_longer_than_a_small_string", 42 );
      allocations_before_failure = 0;
      const auto value = rows.as< int >();
      allocations_before_failure = -1;
      TEST_ASSERT( value == 42 );

      // The next allocation after the separator establishes shared result ownership.
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.get_result.result = []( const auto&, const PGresult* result ) {
         if( !result ) {
            allocations_before_failure = 0;
         }
      };
      c.set_log_handler( log );
      tao::pq::internal::expect< std::bad_alloc >( [ & ] { c.execute( "SELECT 1" ); } );
      c.reset_log_handler();
      TEST_ASSERT( c.execute( "SELECT 2" ).as< int >() == 2 );

      const auto pl = c.pipeline();
      pl->send( "SELECT 1" );
      pl->send( "SELECT 2" );
      pl->sync();
      c.set_log_handler( log );
      try {
         (void)pl->get_result();
         TEST_FAILED;
      }
      catch( const std::bad_alloc& ) {
         TEST_ASSERT( allocations_before_failure == -1 );
      }
      c.reset_log_handler();

      // The first command was consumed even though its public result could not be built.
      TEST_ASSERT( pl->get_result().as< int >() == 2 );
      pl->consume_sync();
      TEST_ASSERT( c.is_idle() );
   }

   void check_pipeline_allocation( tao::pq::connection& c )
   {
      // Opening on the connection needs no extra allocation for a transaction.
      const auto direct = c.direct();
      allocations_before_failure = 100;
      const auto nested = direct->pipeline();
      const auto budget = 100 - std::exchange( allocations_before_failure, -1 );
      nested->finish();
      direct->commit();

      allocations_before_failure = budget;
      const auto pl = c.pipeline();
      allocations_before_failure = -1;
      pl->send( "SELECT 1" );
      pl->sync();
      pl->send( "SELECT 2" );

      const auto log = std::make_shared< tao::pq::log >();
      log->connection.pipeline_sync.before = []( const auto& ) { TEST_FAILED; };
      c.set_log_handler( log );
      allocations_before_failure = 0;
      try {
         pl->sync();
         TEST_FAILED;
      }
      catch( const std::bad_alloc& ) {
         TEST_ASSERT( allocations_before_failure == -1 );
      }
      c.reset_log_handler();

      // The first marker is intact and the second group can still grow.
      pl->send( "SELECT 3" );
      pl->sync();
      TEST_ASSERT( pl->get_result().as< int >() == 1 );
      pl->consume_sync();
      TEST_ASSERT( pl->get_result().as< int >() == 2 );
      TEST_ASSERT( pl->get_result().as< int >() == 3 );
      pl->consume_sync();
      pl->finish();
      TEST_ASSERT( c.is_idle() );
   }

   void check_transaction_allocation( tao::pq::connection& c )
   {
      // Fail each allocation up to the send, including preparation of cleanup SQL.
      const auto log = std::make_shared< tao::pq::log >();
      int submissions = 0;
      const auto stop = [ & ]( const auto&... ) {
         allocations_before_failure = -1;
         ++submissions;
      };
      log->connection.send_query.before = stop;
      log->connection.send_prepare.before = stop;
      log->connection.send_describe_prepared.before = stop;
      log->connection.send_close_prepared.before = stop;
      c.set_log_handler( log );
      const auto construct = [ & ]( const auto& create, const auto expected ) {
         const auto before = submissions;
         for( int i = 0;; ++i ) {
            allocations_before_failure = i;
            try {
               return create();
            }
            catch( const std::bad_alloc& ) {
               TEST_ASSERT( allocations_before_failure == -1 );
               TEST_ASSERT( submissions == before );
               TEST_ASSERT( c.transaction_status() == expected );
            }
         }
      };
      using tao::pq::internal::complete_attempt;
      auto query = construct( [ & ] { return c.execute_start( "SELECT 42" ); }, tao::pq::transaction_status::idle );
      TEST_ASSERT( complete_attempt( query ).as< int >() == 42 );
      const auto direct = construct( [ & ] { return c.direct(); }, tao::pq::transaction_status::idle );
      allocations_before_failure = -1;  // direct() sends no SQL.
      construct( [ & ] { return direct->subtransaction(); }, tao::pq::transaction_status::idle )->rollback();
      complete_attempt( construct( [ & ] { return direct->subtransaction_start(); }, tao::pq::transaction_status::idle ) )->commit();
      direct->commit();
      const auto parent = construct( [ & ] { return c.transaction( { .isolation = tao::pq::isolation_level::serializable } ); }, tao::pq::transaction_status::idle );
      const std::string_view sql = "SELECT $1::integer AS a_long_column_name";
      const auto id = complete_attempt( construct( [ & ] { return c.prepare_start( "a_long_prepared_statement_name", sql ); }, tao::pq::transaction_status::in_transaction ) );
      TEST_ASSERT( complete_attempt( construct( [ & ] { return c.describe_start( id ); }, tao::pq::transaction_status::in_transaction ) ).parameters() == 1 );
      complete_attempt( construct( [ & ] { return c.deallocate_start( id ); }, tao::pq::transaction_status::in_transaction ) );

      // Both identifier types borrow the name. Only the pending operation needs storage before submission.
      const auto check_identifier = [ & ]( const auto& identifier ) {
         c.prepare( identifier.name(), sql );
         allocations_before_failure = 0;
         TEST_ASSERT( c.describe( identifier ).parameters() == 1 );
         allocations_before_failure = 0;
         c.deallocate( identifier );

         c.prepare( identifier.name(), sql );
         allocations_before_failure = 1;
         TEST_ASSERT( complete_attempt( c.describe_start( identifier ) ).parameters() == 1 );
         allocations_before_failure = 1;
         complete_attempt( c.deallocate_start( identifier ) );
      };
      using namespace tao::pq::literals;
      check_identifier( id );
      check_identifier( "a_long_prepared_statement_name"_prepared );

      const auto child = construct( [ & ] { return parent->subtransaction(); }, tao::pq::transaction_status::in_transaction );
      child->rollback();
      const auto nested = complete_attempt( construct( [ & ] { return parent->subtransaction_start(); }, tao::pq::transaction_status::in_transaction ) );
      TEST_ASSERT( complete_attempt( construct( [ & ] { return nested->rollback_start(); }, tao::pq::transaction_status::in_transaction ) ) );
      parent->rollback();
      const auto tr = complete_attempt( construct( [ & ] { return c.transaction_start(); }, tao::pq::transaction_status::idle ) );
      TEST_ASSERT( complete_attempt( construct( [ & ] { return tr->commit_start(); }, tao::pq::transaction_status::in_transaction ) ) );
      c.reset_log_handler();
      TEST_ASSERT( c.is_idle() );
   }

}  // namespace

// Fail one scalar allocation during a pool operation.
#ifdef TAOPQ_TEST_WRAP_NEW
extern "C" auto real_new( std::size_t ) -> void* asm( "__real__Znwm" );
extern "C" auto wrap_new( std::size_t ) -> void* asm( "__wrap__Znwm" );

extern "C" auto wrap_new( const std::size_t size ) -> void*
{
   check_allocation();
   return real_new( size );
}
#else
auto operator new( const std::size_t size ) -> void*
{
   check_allocation();
   if( auto* p = std::malloc( ( size == 0 ) ? 1 : size ) ) {
      return p;
   }
   throw std::bad_alloc();
}

// Inlining this replacement makes GCC diagnose a mismatched new/free pair.
#ifdef __GNUC__
[[gnu::noinline]]
#endif
void operator delete( void* p ) noexcept
{
   std::free( p );
}

void operator delete( void* p, std::size_t ) noexcept
{
   ::operator delete( p );
}

#endif

auto main() -> int
try {
   const auto info = tao::pq::internal::test_database();
   check_connection_parameters( info );
   check_checkout_allocation( info );
   check_reset_allocation( info );
   auto pool = tao::pq::connection_pool::create( info, { .max_connections = 1 } );
   int discarded = 0;
   const auto log = std::make_shared< tao::pq::log >();
   log->connection_pool.discard = [ & ]( const auto& source, const auto& ) {
      const auto stats = source.statistics();
      TEST_ASSERT( ( stats.idle == 0 ) && ( stats.processing == 1 ) );
      ++discarded;
   };
   pool->set_log_handler( log );
   // Failure to allocate the object or its shared control block frees the reservation.
   for( int i = 0; i < 2; ++i ) {
      allocations_before_failure = i;
      try {
         static_cast< void >( pool->connection() );
         TEST_FAILED;
      }
      catch( const std::bad_alloc& ) {
      }
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( discarded == 0 );
   }

   // Returning an item allocates a list node and a new shared ownership control block.
   for( int i = 0; i < 2; ++i ) {
      auto borrowed = pool->connection();
      const std::weak_ptr checkout = borrowed;
      allocations_before_failure = i;
      borrowed.reset();
      const auto remaining = std::exchange( allocations_before_failure, -1 );
      TEST_ASSERT( remaining == -1 );
      TEST_ASSERT( checkout.expired() );
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( discarded == ( i + 1 ) );
   }

   pool->connection().reset();
   TEST_ASSERT( pool->statistics().idle == 1 );
   pool->connection().reset();
   const auto returned = pool->statistics();
   TEST_ASSERT( ( returned.idle == 1 ) && ( returned.borrowed == 0 ) );
   TEST_ASSERT( discarded == 2 );
   pool.reset();

   // Explicit creation also needs an idle list node. Both reservations must
   // be available again after any of these allocations fails.
   pool = tao::pq::connection_pool::create( info, { .max_connections = 1 } );
   for( int i = 0; i < 3; ++i ) {
      allocations_before_failure = i;
      try {
         static_cast< void >( pool->add_connection() );
         TEST_FAILED;
      }
      catch( const std::bad_alloc& ) {
      }
      TEST_ASSERT( pool->statistics().total() == 0 );
   }
   TEST_ASSERT( pool->add_connection() );
   allocations_before_failure = 0;
   try {
      static_cast< void >( pool->snapshot() );
      TEST_FAILED;
   }
   catch( const std::bad_alloc& ) {
   }
   TEST_ASSERT( pool->statistics().idle == 1 );
   TEST_ASSERT( pool->snapshot().idle_created_at.size() == 1 );
   check_notice_allocation( *pool->connection() );
   check_handler_restoration( *pool->connection() );
   check_parameter_allocation( *pool->connection() );
   check_submission_allocation( *pool->connection() );
   check_execute_allocation( *pool );
   check_result_allocation( *pool->connection() );
   check_pipeline_allocation( *pool->connection() );
   check_transaction_allocation( *pool->connection() );
   return 0;
}
catch( const std::exception& e ) {
   std::fprintf( stderr, "exception: %s\n", e.what() );
   return EXIT_FAILURE;
}
