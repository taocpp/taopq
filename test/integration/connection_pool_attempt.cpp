// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/connection_parameters.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection_pool.hpp>
#include <tao/pq/connection_pool_attempt.hpp>
#include <tao/pq/exception.hpp>

namespace
{
   using namespace tao::pq;

   static_assert( !std::is_default_constructible_v< connection_pool_attempt > );
   static_assert( !std::is_copy_constructible_v< connection_pool_attempt > );
   static_assert( !std::is_copy_assignable_v< connection_pool_attempt > );
   static_assert( std::is_nothrow_move_constructible_v< connection_pool_attempt > );
   static_assert( std::is_nothrow_move_assignable_v< connection_pool_attempt > );
   static_assert( std::is_nothrow_destructible_v< connection_pool_attempt > );

   template< typename Exception >
   void reject( const auto& operation )
   {
      try {
         (void)operation();
      }
      catch( const Exception& ) {
         return;
      }
      TEST_FAILED;
   }

   void check_inactive( connection_pool_attempt& attempt )
   {
      reject< std::logic_error >( [ & ] { return attempt.interest(); } );
      reject< std::logic_error >( [ & ] { return attempt.poll(); } );
   }

   void check_capacity( const std::string& info )
   {
      std::string events;
      std::shared_ptr< connection_pool > pool;
      pool = connection_pool::create( info, { .max_connections = 2, .on_change = [ & ] {
                                                TEST_ASSERT( pool->statistics().total() <= 2 );
                                                events += 'N';
                                             } } );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.create.before = [ & ]( const auto& p ) {
         TEST_ASSERT( p.statistics().creating > 0 );
         events += 'C';
      };
      logger->connection_pool.create_abandoned = [ & ]( const auto& p ) {
         TEST_ASSERT( p.statistics().creating == 1 );
         events += 'A';
      };
      logger->connection_pool.create_failed = [ & ]( const auto& ) { TEST_FAILED; };
      logger->connection_pool.create.result = [ & ]( const auto& p, const auto& ) {
         TEST_ASSERT( p.statistics().borrowed == 1 );
         events += 'R';
      };
      logger->connection_pool.borrow = [ & ]( const auto&, const auto& ) { events += 'B'; };
      logger->connection_pool.release = [ & ]( const auto&, const auto& ) { events += 'L'; };
      pool->set_log_handler( logger );
      const auto before = std::chrono::steady_clock::now();
      auto first = pool->connection_start();
      const auto after = std::chrono::steady_clock::now();
      TEST_ASSERT( !first.poll() );
      const auto [ socket, read, write ] = first.interest();
      TEST_ASSERT( !read && write );
      auto second = pool->connection_start();
      TEST_ASSERT( pool->snapshot().statistics.creating == 2 );
      reject< pool_exhausted >( [ & ] { return pool->connection_start(); } );
      reject< pool_exhausted >( [ & ] { return pool->connection(); } );
      TEST_ASSERT( !pool->try_borrow_idle() && !pool->add_connection() );
      TEST_ASSERT( events == "CNCN" );
      auto moved = std::move( first );
      check_inactive( first );
      second = std::move( moved );
      check_inactive( moved );
      TEST_ASSERT( second.interest().socket == socket );
      TEST_ASSERT( events == "CNCNNA" );
      internal::wait_for_interest( second.interest(), PQgetCurrentTimeUSec() + 10'000'000 );
      auto c = internal::complete_attempt( second );
      check_inactive( second );
      TEST_ASSERT( events == "CNCNNANRB" );
      TEST_ASSERT( ( before <= c->created_at() ) && ( c->created_at() <= after ) );
      TEST_ASSERT( PQisnonblocking( c->underlying_raw_ptr() ) == 1 );
      const auto pid = c->backend_pid();
      const std::weak_ptr old = c;
      c.reset();
      TEST_ASSERT( old.expired() && ( pool->statistics().idle == 1 ) );
      events.clear();
      {
         auto ready = pool->connection_start();
         TEST_ASSERT( ( events == "NB" ) && ( pool->statistics().borrowed == 1 ) );
         reject< std::logic_error >( [ & ] { return ready.interest(); } );
      }
      TEST_ASSERT( ( events == "NBLN" ) && ( pool->statistics().idle == 1 ) );
      auto ready = pool->connection_start();
      c = ready.poll();
      check_inactive( ready );
      TEST_ASSERT( c && ( c->backend_pid() == pid ) && old.expired() );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );

      // Overwriting a ready checkout returns it while creation is still pending.
      c.reset();
      events.clear();
      auto ready_checkout = pool->connection_start();
      ready_checkout = pool->connection_start();
      TEST_ASSERT( events == "NBCNLN" );
      const auto counts = pool->statistics();
      TEST_ASSERT( ( counts.idle == 1 ) && ( counts.creating == 1 ) && ( counts.total() == 2 ) );
      TEST_ASSERT( internal::complete_attempt( ready_checkout )->backend_pid() != pid );
      check_inactive( ready_checkout );
   }

   void check_defaults( const std::string& info )
   {
      using namespace std::chrono_literals;
      const auto logger = std::make_shared< tao::pq::log >();
      int initialized = 0;
      int borrowed = 0;
      logger->connection_pool.borrow = [ & ]( const auto&, const auto& ) { ++borrowed; };
      const auto forbid_wait = []( auto, auto ) -> poll::status { TEST_FAILED; };
      const auto pool = connection_pool::create( internal::test_parameters( info ), { .initialize = [ & ]( connection& c ) {
                                                    ++initialized;
                                                    TEST_ASSERT( ( c.timeout() == 5s ) && ( c.log_handler() == logger ) );
                                                    TEST_ASSERT( c.poll_callback().target_type() == typeid( forbid_wait ) );
                                                    c.reset_poll_callback();
                                                    c.reset_timeout();
                                                    c.execute( "SET application_name = 'pool_attempt'" );
                                                 } } );
      pool->set_timeout( 5s );
      pool->set_log_handler( logger );
      pool->set_poll_callback( forbid_wait );
      auto attempt = pool->connection_start();
      pool->reset_timeout();
      pool->reset_log_handler();
      pool->set_poll_callback( {} );
      auto c = internal::complete_attempt( attempt );
      TEST_ASSERT( !c->timeout() && ( c->log_handler() == logger ) );
      TEST_ASSERT( c->poll_callback().target< poll::callback* >() );
      c.reset();
      auto idle = pool->connection_start();
      c = idle.poll();
      TEST_ASSERT( c && !c->timeout() && !c->log_handler() );
      TEST_ASSERT( c->execute( "SHOW application_name" ).as< std::string >() == "pool_attempt" );
      TEST_ASSERT( ( initialized == 1 ) && ( borrowed == 1 ) );
   }

   void check_validation( const std::string& info )
   {
      int reject_pid = 0;
      const auto pool = connection_pool::create( info, { .validate = [ & ]( const connection& c ) {
                                                           if( c.backend_pid() == reject_pid ) {
                                                              throw std::runtime_error( "reject idle" );
                                                           }
                                                           return true;
                                                        },
                                                         .max_connections = 2 } );
      auto a = pool->connection();
      auto b = pool->connection();
      const auto pid = a->backend_pid();
      reject_pid = b->backend_pid();
      a.reset();
      b.reset();
      auto idle = pool->connection_start();
      TEST_ASSERT( idle.poll()->backend_pid() == pid );
      TEST_ASSERT( pool->statistics().idle == 1 );
      reject_pid = pid;
      auto replacement = pool->connection_start();
      TEST_ASSERT( pool->statistics().creating == 1 );
      TEST_ASSERT( internal::complete_attempt( replacement )->backend_pid() != pid );
   }

   void check_failure( const std::shared_ptr< connection_pool >& pool, const bool discard )
   {
      std::string events;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.create_failed = [ & ]( const auto& p ) {
         TEST_ASSERT( std::current_exception() && ( p.statistics().total() == 0 ) );
         events += 'F';
      };
      logger->connection_pool.create_abandoned = []( const auto& ) { TEST_FAILED; };
      logger->connection_pool.discard = [ & ]( const auto&, const auto& ) { events += 'D'; };
      pool->set_log_handler( logger );
      auto attempt = pool->connection_start();
      if( discard ) {
         reject< error >( [ & ] { return internal::complete_attempt( attempt ); } );
      }
      else {
         reject< connection_error >( [ & ] { return internal::complete_attempt( attempt ); } );
      }
      check_inactive( attempt );
      TEST_ASSERT( events == ( discard ? "DF" : "F" ) );
      pool->reset_log_handler();
   }

   void check_nonblocking_mode( const std::string& info )
   {
      bool disable = true;
      connection_pool_options options;
      options.max_connections = 1;
      options.initialize = [ & ]( connection& c ) {
         if( disable ) {
            TEST_ASSERT( PQsetnonblocking( c.underlying_raw_ptr(), 0 ) == 0 );
         }
      };
      const auto pool = connection_pool::create( info, options );
      check_failure( pool, true );
      disable = false;
      auto c = internal::complete_attempt( pool->connection_start() );
      const auto pid = c->backend_pid();
      TEST_ASSERT( PQsetnonblocking( c->underlying_raw_ptr(), 0 ) == 0 );
      c.reset();
      TEST_ASSERT( pool->statistics().total() == 0 );
      auto replacement = pool->connection_start();
      TEST_ASSERT( pool->statistics().creating == 1 );
      c = internal::complete_attempt( replacement );
      TEST_ASSERT( ( c->backend_pid() != pid ) && ( PQisnonblocking( c->underlying_raw_ptr() ) == 1 ) );
   }

   void check_errors( const std::string& info )
   {
      const auto bad = connection_pool::create( "taopq_unknown_option=1", { .max_connections = 1 } );
      reject< connection_error >( [ & ] { return bad->connection_start(); } );
      TEST_ASSERT( bad->statistics().total() == 0 );
      for( const auto* encoding : { "taopq_invalid_encoding", "LATIN1" } ) {
         auto params = internal::test_parameters( info );
         params.add( "client_encoding", encoding );
         check_failure( connection_pool::create( params, { .initialize = []( connection& ) { TEST_FAILED; } } ), false );
      }
      check_failure( connection_pool::create( info, { .validate = []( const connection& ) { return false; } } ), true );
      check_failure( connection_pool::create( info, { .initialize = []( connection& c ) { c.discard_on_return(); } } ), true );
      check_failure( connection_pool::create( info, { .initialize = []( connection& c ) { c.execute( "BEGIN" ); } } ), true );
      std::shared_ptr< connection > retained;
      check_failure( connection_pool::create( info, { .initialize = [ & ]( connection& c ) { retained = c.shared_from_this(); } } ), true );
      retained.reset();
      auto pool = connection_pool::create( info, { .initialize = []( connection& ) { throw std::domain_error( "initialize" ); } } );
      const std::weak_ptr weak = pool;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.create_failed = [ & ]( const auto& p ) {
         pool.reset();
         TEST_ASSERT( !weak.expired() && std::current_exception() && ( p.statistics().total() == 0 ) );
      };
      logger->connection_pool.create_abandoned = []( const auto& ) { TEST_FAILED; };
      pool->set_log_handler( logger );
      auto attempt = pool->connection_start();
      reject< std::domain_error >( [ & ] { return internal::complete_attempt( attempt ); } );
      check_inactive( attempt );
      TEST_ASSERT( weak.expired() );
   }

   void check_lifetime( const std::string& info )
   {
      std::optional< connection_pool_attempt > attempt;
      auto pool = connection_pool::create( info, { .initialize = [ & ]( connection& ) {
                                              check_inactive( *attempt );
                                           } } );
      const std::weak_ptr weak = pool;
      attempt.emplace( pool->connection_start() );
      pool.reset();
      TEST_ASSERT( !weak.expired() );
      const auto c = internal::complete_attempt( *attempt );
      check_inactive( *attempt );
      TEST_ASSERT( weak.expired() );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );

      pool = connection_pool::create( info, { .max_connections = 1 } );
      const std::weak_ptr idle_pool = pool;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection_pool.borrow = [ & ]( const auto&, const auto& ) { pool.reset(); };
      pool->set_log_handler( logger );
      TEST_ASSERT( pool->add_connection() );
      auto ready = pool->connection_start();
      TEST_ASSERT( !pool && !idle_pool.expired() );
      auto reused = ready.poll();
      TEST_ASSERT( reused && idle_pool.expired() );
      reused.reset();

      pool = connection_pool::create( info, { .max_connections = 1, .max_idle_connections = 0 } );
      {
         auto pending = pool->connection_start();
         TEST_ASSERT( !pending.poll() );
      }
      TEST_ASSERT( pool->statistics().total() == 0 );
      auto next = pool->connection_start();
      internal::complete_attempt( next ).reset();
      TEST_ASSERT( pool->statistics().total() == 0 );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_capacity( info );
      check_defaults( info );
      check_validation( info );
      check_nonblocking_mode( info );
      check_errors( info );
      check_lifetime( info );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
