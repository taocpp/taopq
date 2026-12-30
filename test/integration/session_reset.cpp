// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/multiplexed_query.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;

   template< typename Exception >
   void reject( const auto& operation, const std::string_view message = {} )
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         if( !message.empty() ) {
            TEST_ASSERT( e.what() == message );
         }
      }
   }

   auto borrow( connection_pool& pool, const bool async ) -> std::shared_ptr< connection >
   {
      return async ? complete_attempt( pool.connection_start() ) : pool.connection();
   }

   void check_policy( const std::string& info )
   {
      reject< std::invalid_argument >( [ & ] { return connection_pool::create( info, { .reset = static_cast< session_reset >( 255 ) } ); } );
      const auto pool = connection_pool::create( info );
      pool->execute( "SET application_name = 'preserved'" );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.reset.before = []( const auto&, const auto& ) { TEST_FAILED; };
      logger->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      logger->connection.poll.before = []( const auto&... ) { TEST_FAILED; };
      pool->set_log_handler( logger );
      const auto pid = pool->try_borrow_idle()->backend_pid();
      TEST_ASSERT( pool->connection()->backend_pid() == pid );
      auto attempt = pool->connection_start();
      const auto c = attempt.poll();
      TEST_ASSERT( c && ( c->backend_pid() == pid ) );
      c->reset_log_handler();
      TEST_ASSERT( c->execute( "SHOW application_name" ).as< std::string >() == "preserved" );
   }

   void check_state( const std::string& info, connection& other, const bool async )
   {
      int initialized = 0;
      const auto pool = connection_pool::create( info, { .initialize = [ & ]( connection& c ) {
                                                           ++initialized;
                                                           c.prepare( "baseline", "SELECT 42" );
                                                           c.execute( "SET application_name = 'baseline'" );
                                                        },
                                                         .max_connections = 1,
                                                         .reset = session_reset::discard_all } );
      reject< std::logic_error >( [ & ] { return pool->try_borrow_idle(); } );
      TEST_ASSERT( pool->add_connection() );
      reject< std::logic_error >( [ & ] { return pool->try_borrow_idle(); } );
      auto first = pool->connection_start();
      reject< std::logic_error >( [ & ] { return first.interest(); } );
      auto c = first.poll();
      TEST_ASSERT( c && ( initialized == 1 ) );
      const auto pid = c->backend_pid();
      const auto created = c->created_at();
      const auto original = c->execute( "SHOW statement_timeout" ).as< std::string >();
      const auto role = c->execute( "SHOW role" ).as< std::string >();
      c->execute( "SET ROLE " + c->quote_identifier( c->execute( "SELECT current_user" ).as< std::string >() ) );
      c->execute( "SET statement_timeout = '12345ms'" );
      c->execute( "SET application_name = 'changed'" );
      c->execute( "CREATE TEMP TABLE reset_table (id serial)" );
      c->execute( "INSERT INTO reset_table DEFAULT VALUES" );
      TEST_ASSERT( c->execute( "SELECT lastval()" ).as< int >() == 1 );
      const auto statement = c->prepare( "transient", "SELECT 123" );
      c->execute( "SELECT pg_advisory_lock(17430,pg_backend_pid())" );
      c->listen( "taopq_reset" );
      c->set_notification_handler( []( const auto& ) { TEST_FAILED; } );
      const std::weak_ptr previous = c;
      c.reset();
      TEST_ASSERT( previous.expired() && ( pool->statistics().idle == 1 ) );
      pool->erase_invalid();
      TEST_ASSERT( !other.execute( "SELECT pg_try_advisory_xact_lock(17430,$1::integer)", pid ).as< bool >() );
      other.notify( "taopq_reset", "old" );
      reject< std::logic_error >( [ & ] { return pool->try_borrow_idle(); } );
      c = borrow( *pool, async );
      TEST_ASSERT( ( c->backend_pid() == pid ) && ( c->created_at() == created ) && ( initialized == 2 ) );
      TEST_ASSERT( !c->notification_handler() );
      c->set_notification_handler( []( const auto& ) { TEST_FAILED; } );
      c->read_and_dispatch_notifications();
      TEST_ASSERT( c->execute( "SELECT * FROM pg_listening_channels()" ).empty() );
      TEST_ASSERT( other.execute( "SELECT pg_try_advisory_xact_lock(17430,$1::integer)", pid ).as< bool >() );
      TEST_ASSERT( c->execute( "SHOW role" ).as< std::string >() == role );
      TEST_ASSERT( c->execute( "SHOW statement_timeout" ).as< std::string >() == original );
      TEST_ASSERT( c->execute( "SHOW application_name" ).as< std::string >() == "baseline" );
      TEST_ASSERT( c->execute( "SELECT to_regclass('pg_temp.reset_table') IS NULL" ).as< bool >() );
      reject< object_not_in_prerequisite_state >( [ & ] { return c->execute( "SELECT lastval()" ); } );
      reject< invalid_sql_statement_name >( [ & ] { return c->execute( statement ); } );
      TEST_ASSERT( c->execute( prepared( "baseline" ) ).as< int >() == 42 );
      c->discard_on_return();
      c.reset();
      TEST_ASSERT( ( pool->statistics().idle == 0 ) && ( initialized == 2 ) );
      TEST_ASSERT( ( pool->execute( "SELECT 42" ).as< int >() == 42 ) && ( initialized == 3 ) );
   }

   void drain_stream( connection& c, const auto& set_mode )
   {
      const auto tr = c.direct();
      tr->send( "SELECT 1" );
      set_mode( *tr );
      TEST_ASSERT( tr->get_result().size() == 1 );
      TEST_ASSERT( tr->get_result().empty() );
   }

   void check_streaming( const std::string& info, const bool async, const auto& set_mode )
   {
      int queries = 0;
      const auto pool = connection_pool::create( info, { .reset = session_reset::discard_all } );
      auto c = pool->connection();
      const auto pid = c->backend_pid();
      drain_stream( *c, set_mode );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.before = [ & ]( const auto&, const char* text, const auto&... ) {
         TEST_ASSERT( std::string_view( text ) == "DISCARD ALL" );
         ++queries;
      };
      c->set_log_handler( logger );
      pool->set_log_handler( logger );
      c.reset();
      TEST_ASSERT( pool->statistics().idle == 1 );
      pool->erase_invalid();
      TEST_ASSERT( ( pool->statistics().idle == 1 ) && ( queries == 0 ) );

      c = borrow( *pool, async );
      TEST_ASSERT( ( c->backend_pid() == pid ) && ( queries == 1 ) );
      c->reset_log_handler();
      // An intervening ordinary query would mask a failure to clear the streaming mode.
      const auto pl = c->pipeline();
      pl->send( "SELECT generate_series(1, 3)" );
      pl->sync();
      TEST_ASSERT( pl->get_result().size() == 3 );
      pl->consume_sync();
      pl->finish();
   }

   struct counting_poller
   {
      int& copies;
      int calls = 0;

      explicit counting_poller( int& count ) noexcept
         : copies( count )
      {}

      counting_poller( const counting_poller& other )
         : copies( other.copies ),
           calls( other.calls )
      {
         ++copies;
      }

      counting_poller( counting_poller&& ) noexcept = default;

      auto operator()( socket_interest interest, std::optional< std::chrono::milliseconds > timeout ) -> poll::status
      {
         ++calls;
         return internal::poll( interest, timeout );
      }
   };

   void check_poll_copy( const std::string& info, const bool async )
   {
      int copies = 0;
      int calls = 0;
      const auto poll_count = []( const std::function< poll::callback >& callback ) {
         const auto* target = callback.target< counting_poller >();
         TEST_ASSERT( target );
         return target->calls;
      };
      const auto initialize = [ & ]( connection& c ) {
         // Exercise the same callable even when all database responses are already buffered.
         (void)c.poll_callback()( { .socket = c.socket(), .read = true, .write = true }, std::chrono::milliseconds::zero() );
         calls = poll_count( c.poll_callback() );
      };
      const auto pool = connection_pool::create( info, { .initialize = initialize, .reset = session_reset::discard_all } );
      pool->set_poll_callback( counting_poller( copies ) );
      for( int i = 0; i < 2; ++i ) {
         copies = 0;
         const auto c = borrow( *pool, async );
         TEST_ASSERT( ( copies == 1 ) && ( calls > 0 ) );
         TEST_ASSERT( poll_count( c->poll_callback() ) == calls );
         TEST_ASSERT( poll_count( pool->poll_callback() ) == 0 );
      }
   }

   void check_failures( const std::string& info, const bool async )
   {
      enum class failure
      {
         initialization,
         validation,
         retained,
         blocking,
         encoding,
         streaming,
         reset_owner,
         reset_discard,
         reject_sql
      };
      for( const auto mode : { failure::initialization, failure::validation, failure::retained, failure::blocking, failure::encoding, failure::streaming, failure::reset_owner, failure::reset_discard, failure::reject_sql } ) {
         int calls = 0;
         std::shared_ptr< connection > retained;
         connection_pool_options options;
         options.reset = session_reset::discard_all;
         options.max_connections = 1;
         options.validate = [ & ]( const connection& ) { return ( calls != 2 ) || ( mode != failure::validation ); };
         options.initialize = [ & ]( connection& c ) {
            if( ++calls == 2 ) {
               switch( mode ) {
                  case failure::initialization:
                     throw std::domain_error( "reset initializer" );
                  case failure::retained:
                     retained = c.shared_from_this();
                     break;
                  case failure::blocking:
                     TEST_ASSERT( PQsetnonblocking( c.underlying_raw_ptr(), 0 ) == 0 );
                     break;
                  case failure::encoding:
                     c.execute( "SET client_encoding = 'LATIN1'" );
                     break;
                  case failure::streaming:
                     drain_stream( c, []( auto& tr ) { tr.set_single_row_mode(); } );
                     break;
                  default:
                     break;
               }
            }
         };
         const auto pool = connection_pool::create( info, std::move( options ) );
         const auto pid = pool->connection()->backend_pid();
         std::string events;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection_pool.reset.before = [ & ]( const auto& p, const connection& c ) {
            TEST_ASSERT( p.statistics().processing == 1 );
            events += 'R';
            if( ( mode == failure::reset_owner ) || ( mode == failure::reset_discard ) ) {
               // Inject failures after idle validation. Ownership must be checked first.
               auto& candidate = const_cast< connection& >( c );
               candidate.discard_on_return();
               if( mode == failure::reset_owner ) {
                  retained = candidate.shared_from_this();
               }
            }
            if( mode == failure::reject_sql ) {
               // Introduce a transaction after the reuse check to force PostgreSQL to reject DISCARD ALL.
               auto* raw = const_cast< PGconn* >( c.underlying_raw_ptr() );
               const std::unique_ptr< PGresult, decltype( &PQclear ) > result( PQexec( raw, "BEGIN" ), &PQclear );
               TEST_ASSERT( result && ( PQresultStatus( result.get() ) == PGRES_COMMAND_OK ) );
            }
         };
         logger->connection_pool.reset.result = []( const auto&, const auto& ) { TEST_FAILED; };
         logger->connection_pool.discard = [ & ]( const auto&, const auto& ) { events += 'D'; };
         logger->connection_pool.reset_failed = [ & ]( const auto& p ) {
            TEST_ASSERT( std::current_exception() && ( p.statistics().total() == 0 ) );
            events += 'F';
         };
         pool->set_log_handler( logger );
         const auto checkout = [ & ] { return borrow( *pool, async ); };
         if( mode == failure::initialization ) {
            reject< std::domain_error >( checkout );
         }
         else if( mode == failure::reject_sql ) {
            reject< active_sql_transaction >( checkout );
         }
         else if( mode == failure::reset_owner ) {
            reject< error >( checkout, "connection has another owner after DISCARD ALL" );
            TEST_ASSERT( calls == 1 );
         }
         else if( mode == failure::reset_discard ) {
            reject< error >( checkout, "pool validation failed after DISCARD ALL: connection marked for discard" );
            TEST_ASSERT( calls == 1 );
         }
         else if( mode == failure::streaming ) {
            reject< error >( checkout, "pool validation failed after initialization: streaming mode requires a regular query before reuse" );
         }
         else {
            reject< error >( checkout );
         }
         TEST_ASSERT( ( events == "RDF" ) && ( pool->statistics().total() == 0 ) );
         TEST_ASSERT( !retained || !retained->is_open() );
         pool->reset_log_handler();
         TEST_ASSERT( pool->connection()->backend_pid() != pid );
      }
   }

   void check_reset_defaults( const std::string& info )
   {
      using namespace std::chrono_literals;
      std::optional< connection_pool_attempt > attempt;
      const auto logger = std::make_shared< tao::pq::log >();
      const auto forbid_wait = []( auto, auto ) -> poll::status { TEST_FAILED; };
      const auto check_defaults = [ & ]( const connection& c ) {
         TEST_ASSERT( ( c.timeout() == 5s ) && ( c.log_handler() == logger ) );
         TEST_ASSERT( c.poll_callback().target_type() == typeid( forbid_wait ) );
      };
      const auto replacement = std::make_shared< tao::pq::log >();
      const auto poll = []( auto interest, auto timeout ) { return internal::poll( interest, timeout ); };
      bool borrowed = false;
      logger->connection_pool.borrow = [ & ]( const auto&, const connection& c ) {
         TEST_ASSERT( c.log_handler() == replacement );
         borrowed = true;
      };
      bool returned = false;
      const auto validate = [ & ]( const connection& c ) {
         if( borrowed ) {
            TEST_ASSERT( !c.timeout() && !c.log_handler() );
            TEST_ASSERT( c.poll_callback().target< poll::callback* >() );
            returned = true;
         }
         return true;
      };
      bool initialized = false;
      const auto initialize = [ & ]( connection& c ) {
         if( attempt ) {
            check_defaults( c );
            c.set_timeout( 10s );
            c.set_poll_callback( poll );
            c.set_log_handler( replacement );
            reject< std::logic_error >( [ & ] { return attempt->interest(); } );
            reject< std::logic_error >( [ & ] { return attempt->poll(); } );
            initialized = true;
         }
      };
      const auto pool = connection_pool::create( info, { .validate = validate, .initialize = initialize, .reset = session_reset::discard_all } );
      const auto pid = pool->connection()->backend_pid();
      pool->set_timeout( 5s );
      pool->set_poll_callback( forbid_wait );
      pool->set_log_handler( logger );
      attempt.emplace( pool->connection_start() );
      pool->reset_timeout();
      pool->reset_poll_callback();
      pool->reset_log_handler();
      auto c = complete_attempt( *attempt );
      TEST_ASSERT( initialized && borrowed && ( c->backend_pid() == pid ) && ( pool->statistics().borrowed == 1 ) );
      TEST_ASSERT( ( c->timeout() == 10s ) && ( c->log_handler() == replacement ) );
      TEST_ASSERT( c->poll_callback().target_type() == typeid( poll ) );
      c.reset();
      TEST_ASSERT( returned && ( pool->statistics().idle == 1 ) );
   }

   void check_lifecycle( const std::string& info )
   {
      std::string events;
      const auto pool = connection_pool::create( info, { .max_connections = 1, .on_change = [ & ] { events += 'N'; }, .reset = session_reset::discard_all } );
      const auto pid = pool->connection()->backend_pid();
      pool->set_timeout( std::chrono::milliseconds::zero() );
      pool->set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.reset.before = [ & ]( const auto& p, const auto& c ) {
         TEST_ASSERT( ( p.statistics().processing == 1 ) && ( c.backend_pid() == pid ) );
         events += 'R';
      };
      logger->connection.send_query.before = [ & ]( const auto&, const char* text, const auto&... ) {
         TEST_ASSERT( std::string_view( text ) == "DISCARD ALL" );
         events += 'S';
      };
      logger->connection_pool.reset.result = [ & ]( const auto& p, const auto& ) {
         const auto stats = p.statistics();
         TEST_ASSERT( ( stats.borrowed == 1 ) && ( stats.processing == 0 ) );
         events += 'C';
      };
      logger->connection_pool.borrow = [ & ]( const auto&, const auto& ) { events += 'B'; };
      logger->connection_pool.discard = [ & ]( const auto&, const auto& ) { events += 'D'; };
      logger->connection_pool.reset_abandoned = [ & ]( const auto& p ) {
         TEST_ASSERT( p.statistics().total() == 0 );
         events += 'A';
      };
      pool->set_log_handler( logger );
      events.clear();
      auto attempt = pool->connection_start();
      const auto during_reset = pool->statistics();
      TEST_ASSERT( ( during_reset.processing == 1 ) && ( during_reset.idle == 0 ) );
      reject< pool_exhausted >( [ & ] { return pool->connection(); } );
      reject< pool_exhausted >( [ & ] { return pool->connection_start(); } );
      auto moved = std::move( attempt );
      pool->reset_log_handler();
      auto c = complete_attempt( moved );
      TEST_ASSERT( ( events == "RSNNCB" ) && ( c->backend_pid() == pid ) );
      reject< std::logic_error >( [ & ] { return moved.poll(); } );
      c.reset();
      pool->set_log_handler( logger );
      events.clear();
      {
         const auto pending = pool->connection_start();
         TEST_ASSERT( events == "RSN" );
      }
      TEST_ASSERT( events == "RSNDNA" );
      pool->reset_log_handler();
      TEST_ASSERT( complete_attempt( pool->connection_start() )->backend_pid() != pid );
   }

   enum class interruption
   {
      timeout,
      disconnect,
      overwrite,
      destroy
   };

   void check_pending( const std::string& info, connection& other, const interruption mode )
   {
      const auto pool = connection_pool::create( info, { .max_connections = 2, .reset = session_reset::discard_all } );
      const auto pid = pool->connection()->backend_pid();
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17431,$1::integer)", pid );
      std::optional< connection_pool_attempt > attempt;
      bool injected = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_result.result = [ & ]( const connection& c, const PGresult* result ) {
         if( !injected && result && ( c.backend_pid() == pid ) ) {
            injected = true;
            TEST_ASSERT( PQresultStatus( result ) == PGRES_COMMAND_OK );
            // Substitute a blocked query for the separator after CommandComplete.
            auto* raw = const_cast< PGconn* >( c.underlying_raw_ptr() );
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "SELECT pg_advisory_xact_lock(17431,pg_backend_pid())" ) == 1 );
            if( mode == interruption::destroy ) {
               reject< std::logic_error >( [ & ] { return attempt->poll(); } );
               reject< std::logic_error >( [ & ] { return attempt->interest(); } );
            }
         }
      };
      pool->set_log_handler( logger );
      if( mode == interruption::timeout ) {
         pool->set_poll_callback( [ & ]( auto interest, auto ) {
            if( injected ) {
               return poll::status::timeout;
            }
            TEST_ASSERT( PQsocketPoll( interest.socket, interest.read, interest.write, PQgetCurrentTimeUSec() + 10'000'000 ) == 1 );
            return poll::status::readable;
         } );
         reject< timeout_reached >( [ & ] { return pool->connection(); } );
      }
      else {
         pool->set_timeout( std::chrono::milliseconds::zero() );
         pool->set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
         attempt.emplace( pool->connection_start() );
         const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
         while( !injected ) {
            TEST_ASSERT( !attempt->poll() );
            if( !injected ) {
               internal::wait_for_interest( attempt->interest(), deadline );
            }
         }
         if( mode == interruption::destroy ) {
            TEST_ASSERT( pool->statistics().processing == 1 );
            attempt.reset();
         }
         else {
            TEST_ASSERT( !attempt->poll() && attempt->interest().read && !attempt->interest().write );
            TEST_ASSERT( pool->statistics().processing == 1 );
            if( mode == interruption::overwrite ) {
               *attempt = pool->connection_start();
               const auto stats = pool->statistics();
               TEST_ASSERT( ( stats.processing == 0 ) && ( stats.creating == 1 ) );
               attempt.reset();
            }
            else {
               // A second checkout and query can finish while reset is blocked.
               const auto peer = complete_attempt( pool->connection_start() );
               const auto tr = peer->direct();
               tr->send( "SELECT 42" );
               multiplexed::operation query{ deadline };
               multiplexed::operation reset{ deadline };
               reset.wait( attempt->interest() );
               while( !query.finished && multiplexed::next_turn( { &reset, &query } ) ) {
                  if( reset.ready() ) {
                     TEST_ASSERT( !attempt->poll() );
                     reset.wait( attempt->interest() );
                  }
                  if( const auto r = multiplexed::read_result( query, *tr ) ) {
                     TEST_ASSERT( r->as< int >() == 42 );
                  }
               }
               const auto resetting = pool->statistics();
               TEST_ASSERT( ( resetting.processing == 1 ) && ( resetting.borrowed == 1 ) );
               peer->discard_on_return();
               TEST_ASSERT( blocker->execute( "SELECT pg_terminate_backend($1)", pid ).as< bool >() );
               reject< error >( [ & ] { return complete_attempt( *attempt ); } );
               reject< std::logic_error >( [ & ] { return attempt->poll(); } );
            }
         }
      }
      TEST_ASSERT( injected && ( pool->statistics().total() == 0 ) );
      pool->reset_log_handler();
      blocker->rollback();
   }

   void run()
   {
      const auto info = internal::test_database();
      check_policy( info );
      const auto other = connection::create( info );
      for( const bool async : { false, true } ) {
         check_state( info, *other, async );
         check_streaming( info, async, []( auto& tr ) { tr.set_single_row_mode(); } );
         check_streaming( info, async, []( auto& tr ) { tr.set_chunk_mode( { .rows_per_chunk = 2 } ); } );
         check_poll_copy( info, async );
         check_failures( info, async );
      }
      check_lifecycle( info );
      check_reset_defaults( info );
      auto pool = connection_pool::create( info, { .reset = session_reset::discard_all } );
      const std::weak_ptr weak = pool;
      const auto pid = pool->connection()->backend_pid();
      auto attempt = pool->connection_start();
      pool.reset();
      TEST_ASSERT( !weak.expired() );
      const auto c = complete_attempt( attempt );
      TEST_ASSERT( weak.expired() && ( c->backend_pid() == pid ) );
      for( const auto mode : { interruption::timeout, interruption::disconnect, interruption::overwrite, interruption::destroy } ) {
         check_pending( info, *other, mode );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
