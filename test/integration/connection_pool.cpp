// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <functional>
#include <future>
#include <latch>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   void check_exhausted( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const tao::pq::pool_exhausted& ) {
      }
   }

   template< typename Pool >
   concept can_get = requires( Pool& pool ) { pool.get(); };

   using pool_type = tao::pq::connection_pool;
   static_assert( std::is_final_v< pool_type > );
   static_assert( !std::is_polymorphic_v< pool_type > );
   static_assert( !can_get< pool_type > );
   static_assert( std::is_same_v< decltype( std::declval< pool_type& >().shared_from_this() ), std::shared_ptr< pool_type > > );
   static_assert( std::is_same_v< decltype( std::declval< pool_type& >().weak_from_this() ), std::weak_ptr< pool_type > > );
   using string_factory = std::shared_ptr< pool_type > ( * )( const std::string_view&, tao::pq::connection_pool_options );
   static_assert( requires { static_cast< string_factory >( &pool_type::create ); } );

   // libpq rejects this option before attempting a network connection.
   constexpr auto invalid_info = "taopq_unknown_option=1";

   void check_counts( const pool_type& pool, const std::size_t idle, const std::size_t borrowed )
   {
      const auto stats = pool.statistics();
      TEST_ASSERT( stats.idle == idle );
      TEST_ASSERT( stats.borrowed == borrowed );
   }

   void check_lifecycle( const std::string& info )
   {
      bool reject_next = false;
      const auto validate = [ & ]( const auto& ) { return !std::exchange( reject_next, false ); };
      const auto pool = tao::pq::connection_pool::create( info, { .validate = validate, .max_connections = 1 } );
      std::vector< std::string > events;
      const auto log = std::make_shared< tao::pq::log >();
      auto& hooks = log->connection_pool;
      const auto record = [ & ]( const char* event ) {
         return [ &, event ]( const tao::pq::connection_pool& source, const tao::pq::connection& c ) {
            TEST_ASSERT( &source == pool.get() );
            TEST_ASSERT( source.log_handler() == log );
            TEST_ASSERT( source.statistics().idle == 0 );
            TEST_ASSERT( c.is_open() );
            events.emplace_back( event );
            throw std::logic_error( "logging failed" );
         };
      };
      hooks.create.before = [ & ]( const auto& source ) {
         const auto stats = source.statistics();
         TEST_ASSERT( stats.borrowed == 0 );
         TEST_ASSERT( stats.creating == 1 );
         events.emplace_back( "create" );
         throw std::logic_error( "logging failed" );
      };
      hooks.create.result = record( "created" );
      hooks.create_failed = [ & ]( const auto& source ) {
         TEST_ASSERT( source.statistics().total() == 0 );
         TEST_ASSERT( std::current_exception() );
         events.emplace_back( "failed" );
         throw std::logic_error( "logging failed" );
      };
      hooks.borrow = record( "borrow" );
      hooks.release = record( "release" );
      hooks.discard = record( "discard" );
      pool->set_log_handler( log );

      const auto failing = pool_type::create( invalid_info );
      failing->set_log_handler( log );
      try {
         std::ignore = failing->connection();
         TEST_FAILED;
      }
      catch( const tao::pq::connection_error& ) {
      }
      TEST_ASSERT( events == std::vector< std::string >{ "create", "failed" } );
      TEST_ASSERT( pool->shared_from_this() == pool );
      TEST_ASSERT( pool->weak_from_this().lock() == pool );
      events.clear();
      {
         auto conn = pool->connection();
         const auto tr = conn->direct();
         conn->set_log_handler( std::make_shared< tao::pq::log >() );
         conn.reset();
         TEST_ASSERT( events == std::vector< std::string >{ "create", "created", "borrow" } );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "create", "created", "borrow", "release" } );
      events.clear();
      TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( events == std::vector< std::string >{ "borrow", "release" } );

      events.clear();
      reject_next = true;
      pool->erase_invalid();
      TEST_ASSERT( events == std::vector< std::string >{ "discard" } );
      TEST_ASSERT( pool->connection() );
      events.clear();
      reject_next = true;
      {
         const auto conn = pool->connection();
         TEST_ASSERT( events == std::vector< std::string >{ "discard", "create", "created", "borrow" } );
         events.clear();
         conn->reset_log_handler();
         reject_next = true;
      }
      TEST_ASSERT( events == std::vector< std::string >{ "release", "discard" } );
      TEST_ASSERT( pool->statistics().idle == 0 );
      events.clear();
      {
         const auto conn = pool->connection();
         const auto replacement = std::make_shared< tao::pq::log >();
         replacement->connection_pool.release = [ &events ]( const auto&, const auto& ) { events.emplace_back( "new release" ); };
         pool->set_log_handler( replacement );
         TEST_ASSERT( conn->log_handler() == log );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "create", "created", "borrow", "new release" } );
      pool->reset_log_handler();
   }

   void check_initialization( const std::string& info )
   {
      using namespace std::chrono_literals;
      using namespace tao::pq::literals;
      const auto log = std::make_shared< tao::pq::log >();
      auto poll = []( auto interest, auto timeout ) {
         return tao::pq::internal::poll( interest, timeout );
      };
      std::vector< std::string > events;
      log->connection_pool.create.before = [ & ]( const auto& ) { events.emplace_back( "create" ); };
      log->connection_pool.create.result = [ & ]( const auto&, const auto& ) { events.emplace_back( "created" ); };
      const auto check_defaults = [ & ]( const tao::pq::connection& c ) {
         TEST_ASSERT( c.timeout() == 30s );
         TEST_ASSERT( c.log_handler() == log );
         TEST_ASSERT( c.poll_callback().target< decltype( poll ) >() );
         TEST_ASSERT( !c.notification_handler() );
         TEST_ASSERT( !c.notification_handler( "init" ) );
      };
      log->connection_pool.borrow = [ & ]( const auto&, const auto& c ) {
         TEST_ASSERT( !c.notification_handler() && !c.notification_handler( "init" ) );
         events.emplace_back( "borrow" );
      };
      log->connection.send_prepare.before = [ & ]( const auto&, const char*, const char* ) { events.emplace_back( "prepare" ); };
      tao::pq::connection_pool_options options;
      options.initialize = [ & ]( tao::pq::connection& c ) {
         check_defaults( c );
         const auto tr = c.transaction();
         tr->execute( "CREATE TEMP TABLE pool_init AS SELECT 40 AS n" );
         tr->commit();
         c.prepare( "lookup", "SELECT n + $1::int FROM pool_init" );
         c.set_timeout( 10s );
         c.reset_log_handler();
         c.reset_poll_callback();
         c.set_notification_handler( []( const auto& ) {} );
         c.set_notification_handler( "init", []( const auto& ) {} );
      };
      options.validate = [ & ]( const auto& ) {
         events.emplace_back( "validate" );
         return true;
      };
      const auto pool = tao::pq::connection_pool::create( info, options );
      pool->set_timeout( 30s );
      pool->set_poll_callback( poll );
      pool->set_log_handler( log );
      TEST_ASSERT( events.empty() );
      const auto first = pool->connection();
      TEST_ASSERT( ( first->timeout() == 10s ) && !first->log_handler() );
      TEST_ASSERT( first->poll_callback().target< tao::pq::poll::callback* >() );
      TEST_ASSERT( events == std::vector< std::string >{ "create", "prepare", "validate", "created", "borrow" } );
      events.clear();
      // Holding the first session forces a second physical connection.
      TEST_ASSERT( pool->execute( "lookup"_prepared, 2 ).as< int >() == 42 );
      TEST_ASSERT( events == std::vector< std::string >{ "create", "prepare", "validate", "created", "borrow", "validate" } );
      events.clear();
      const tao::pq::prepared lookup( "lookup" );
      TEST_ASSERT( pool->execute( lookup, 3 ).as< int >() == 43 );
      TEST_ASSERT( events == std::vector< std::string >{ "validate", "borrow", "validate" } );
      pool->connection()->deallocate( lookup );
      events.clear();
      try {
         pool->execute( lookup, 4 );
         TEST_FAILED;
      }
      catch( const tao::pq::invalid_sql_statement_name& e ) {
         TEST_ASSERT( e.sqlstate == "26000" );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "validate", "borrow", "validate" } );
      TEST_ASSERT( first->execute( lookup, 4 ).as< int >() == 44 );
      TEST_ASSERT( pool->statistics().idle == 1 );

      const auto reused = pool->connection();
      check_defaults( *reused );
      TEST_ASSERT( pool->add_connection() );
      const auto added = pool->try_borrow_idle();
      TEST_ASSERT( added );
      check_defaults( *added );
      TEST_ASSERT( added->execute( lookup, 5 ).as< int >() == 45 );
   }

   void check_pool_error( const auto& operation, const std::string_view message )
   {
      try {
         std::ignore = operation();
         TEST_FAILED;
      }
      catch( const tao::pq::error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( tao::pq::error ) );
         TEST_ASSERT( e.what() == message );
      }
   }

   void check_initialization_failures( const std::string& info )
   {
      using namespace tao::pq::literals;
      std::vector< std::string > events;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.discard = [ & ]( const auto&, const auto& ) { events.emplace_back( "discard" ); };
      log->connection_pool.create_failed = [ & ]( const auto& ) {
         TEST_ASSERT( std::current_exception() );
         events.emplace_back( "failed" );
      };
      log->connection_pool.borrow = [ & ]( const auto&, const auto& ) { events.emplace_back( "borrow" ); };
      log->connection_pool.release = [ & ]( const auto&, const auto& ) { events.emplace_back( "release" ); };
      std::weak_ptr< tao::pq::connection > candidate;
      std::shared_ptr< tao::pq::connection > retained;
      int attempt = 0;
      tao::pq::connection_pool_options options;
      options.max_connections = 1;
      options.initialize = [ & ]( tao::pq::connection& c ) {
         candidate = c.weak_from_this();
         c.prepare( "ready", "SELECT 42" );
         switch( ++attempt ) {
            case 1:
               throw std::runtime_error( "configuration failed" );
            case 2:
               c.execute( "BEGIN" );
               break;
            case 3:
               retained = c.shared_from_this();
               break;
            case 4:
               c.discard_on_return();
               break;
         }
      };
      options.validate = [ & ]( const auto& ) {
         events.emplace_back( "validate" );
         return true;
      };
      const auto pool = tao::pq::connection_pool::create( info, options );
      pool->set_log_handler( log );
      try {
         std::ignore = pool->connection();
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string( e.what() ) == "configuration failed" );
      }
      TEST_ASSERT( candidate.expired() );
      TEST_ASSERT( events == std::vector< std::string >{ "discard", "failed" } );
      TEST_ASSERT( pool->statistics().total() == 0 );
      events.clear();
      check_pool_error( [ & ] { return pool->connection(); }, "pool validation failed after initialization: a database transaction is already active" );
      TEST_ASSERT( candidate.expired() );
      TEST_ASSERT( events == std::vector< std::string >{ "discard", "failed" } );
      events.clear();
      check_pool_error( [ & ] { return pool->connection(); }, "connection has another owner after initialization" );
      TEST_ASSERT( retained );
      retained.reset();
      TEST_ASSERT( candidate.expired() );
      TEST_ASSERT( events == std::vector< std::string >{ "discard", "failed" } );
      TEST_ASSERT( pool->statistics().total() == 0 );
      events.clear();
      check_pool_error( [ & ] { return pool->add_connection(); }, "pool validation failed after initialization: connection marked for discard" );
      TEST_ASSERT( candidate.expired() );
      TEST_ASSERT( events == std::vector< std::string >{ "discard", "failed" } );
      TEST_ASSERT( pool->statistics().total() == 0 );
      events.clear();
      TEST_ASSERT( pool->execute( "ready"_prepared ).as< int >() == 42 );
      TEST_ASSERT( events == std::vector< std::string >{ "validate", "borrow", "release", "validate" } );
      TEST_ASSERT( pool->statistics().idle == 1 );
   }

   void check_client_encoding( const std::string& info )
   {
      int validations = 0;
      bool change_encoding = true;
      tao::pq::connection_pool_options options;
      options.max_connections = 1;
      options.initialize = [ & ]( tao::pq::connection& c ) {
         if( change_encoding ) {
            c.execute( "SET client_encoding TO 'LATIN1'" );
         }
      };
      options.validate = [ & ]( const auto& ) {
         ++validations;
         return true;
      };
      const auto pool = tao::pq::connection_pool::create( info, options );
      check_pool_error( [ & ] { return pool->add_connection(); }, "pool validation failed after initialization: client encoding must be UTF8" );
      TEST_ASSERT( validations == 0 );
      TEST_ASSERT( pool->statistics().total() == 0 );

      change_encoding = false;
      pool->execute( "SET client_encoding TO 'LATIN1'" );
      TEST_ASSERT( validations == 1 );  // Only the initial checkout reached the callback.
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( !pool->try_borrow_idle() );
      TEST_ASSERT( pool->execute( "SHOW client_encoding" ).as< std::string >() == "UTF8" );
      TEST_ASSERT( pool->statistics().idle == 1 );
   }

   void check_nonblocking_mode( const std::string& info )
   {
      bool disable = true;
      tao::pq::connection_pool_options options;
      options.max_connections = 1;
      options.initialize = [ & ]( tao::pq::connection& c ) {
         TEST_ASSERT( PQisnonblocking( c.underlying_raw_ptr() ) == 1 );
         if( disable ) {
            TEST_ASSERT( PQsetnonblocking( c.underlying_raw_ptr(), 0 ) == 0 );
         }
      };
      options.validate = []( const tao::pq::connection& c ) {
         TEST_ASSERT( PQisnonblocking( c.underlying_raw_ptr() ) == 1 );
         return true;
      };
      const auto pool = pool_type::create( info, options );
      check_pool_error( [ & ] { return pool->add_connection(); }, "pool validation failed after initialization: libpq nonblocking mode is disabled" );
      TEST_ASSERT( pool->statistics().total() == 0 );

      disable = false;
      auto c = pool->connection();
      const auto pid = c->backend_pid();
      TEST_ASSERT( PQsetnonblocking( c->underlying_raw_ptr(), 0 ) == 0 );
      c.reset();
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( !pool->try_borrow_idle() );

      c = pool->connection();
      const auto replacement = c->backend_pid();
      TEST_ASSERT( ( replacement != pid ) && ( PQisnonblocking( c->underlying_raw_ptr() ) == 1 ) );
      TEST_ASSERT( PQsetnonblocking( c->underlying_raw_ptr(), 0 ) == 0 );
      TEST_ASSERT( PQsetnonblocking( c->underlying_raw_ptr(), 1 ) == 0 );
      c.reset();
      c = pool->try_borrow_idle();
      TEST_ASSERT( c && ( c->backend_pid() == replacement ) );
   }

   void check_validation( const std::string& info )
   {
      using clock = std::chrono::steady_clock;
      static_assert( std::is_same_v< decltype( &tao::pq::connection::created_at ), clock::time_point ( tao::pq::connection::* )() const noexcept > );
      auto cutoff = clock::now();
      int checks = 0;
      bool cleaning = false;
      std::weak_ptr< tao::pq::connection_pool > owner;
      const auto validate = [ & ]( const tao::pq::connection& c ) {
         ++checks;
         // Taking the pool lock here must also work during erase_invalid().
         if( cleaning ) {
            const auto stats = owner.lock()->statistics();
            TEST_ASSERT( ( stats.idle == 1 ) && ( stats.processing == 1 ) && ( stats.total() == 2 ) );
         }
         TEST_ASSERT( c.is_idle() );
         TEST_ASSERT( c.pipeline_status() == tao::pq::pipeline_status::off );
         return c.created_at() >= cutoff;
      };
      const auto pool = tao::pq::connection_pool::create( info, { .validate = validate } );
      owner = pool;
      auto conn = pool->connection();
      const auto created = conn->created_at();
      TEST_ASSERT( ( cutoff <= created ) && ( created <= clock::now() ) );
      TEST_ASSERT( checks == 1 );
      conn.reset();
      TEST_ASSERT( checks == 2 );
      pool->erase_invalid();
      TEST_ASSERT( checks == 3 );
      TEST_ASSERT( pool->statistics().idle == 1 );
      conn = pool->connection();
      TEST_ASSERT( checks == 4 );
      TEST_ASSERT( conn->created_at() == created );

      // Move the cutoff instead of waiting for a real connection to age.
      cutoff = clock::time_point::max();
      conn.reset();
      TEST_ASSERT( checks == 5 );
      TEST_ASSERT( pool->statistics().idle == 0 );
      cutoff = clock::time_point::min();
      pool->execute( "BEGIN" );
      TEST_ASSERT( checks == 6 );
      TEST_ASSERT( pool->statistics().idle == 0 );
      pool->connection()->pipeline()->send( "SELECT 42" );
      TEST_ASSERT( checks == 7 );
      TEST_ASSERT( pool->statistics().idle == 0 );

      conn = pool->connection();
      TEST_ASSERT( pool->connection() );
      conn.reset();
      TEST_ASSERT( pool->statistics().idle == 2 );
      cleaning = true;
      const auto before = checks;
      pool->erase_invalid();
      TEST_ASSERT( checks == ( before + 2 ) );
      TEST_ASSERT( pool->statistics().idle == 2 );
   }

   void check_validation_failures( const std::string& info )
   {
      bool reject = true;
      bool fail = false;
      const auto validate = [ & ]( const auto& ) {
         if( fail ) {
            throw std::runtime_error( "validation failed" );
         }
         return !reject;
      };
      const auto pool = tao::pq::connection_pool::create( info, { .validate = validate } );
      std::vector< std::string > events;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.validation_failed = [ & ]( const auto&, const auto& ) {
         TEST_ASSERT( std::current_exception() );
         events.emplace_back( "exception" );
         throw std::logic_error( "logging failed" );
      };
      log->connection_pool.discard = [ & ]( const auto&, const auto& ) { events.emplace_back( "discard" ); };
      log->connection_pool.create_failed = [ & ]( const auto& ) { events.emplace_back( "failed" ); };
      log->connection_pool.release = [ & ]( const auto&, const auto& ) { events.emplace_back( "release" ); };
      log->connection_pool.borrow = [ & ]( const auto&, const auto& ) { events.emplace_back( "borrow" ); };
      pool->set_log_handler( log );
      check_pool_error( [ & ] { return pool->connection(); }, "pool validation failed after initialization: validation callback rejected the connection" );
      TEST_ASSERT( events == std::vector< std::string >{ "discard", "failed" } );
      check_counts( *pool, 0, 0 );
      events.clear();
      reject = false;
      {
         const auto conn = pool->connection();
         fail = true;
      }
      TEST_ASSERT( events == std::vector< std::string >{ "borrow", "release", "exception", "discard" } );
      TEST_ASSERT( pool->statistics().idle == 0 );
      events.clear();
      fail = false;
      TEST_ASSERT( pool->connection() );
      fail = true;
      pool->erase_invalid();
      TEST_ASSERT( events == std::vector< std::string >{ "borrow", "release", "exception", "discard" } );
      TEST_ASSERT( pool->statistics().idle == 0 );
      events.clear();
      check_pool_error( [ & ] { return pool->connection(); }, "pool validation failed after initialization: validation callback threw an exception" );
      TEST_ASSERT( events == std::vector< std::string >{ "exception", "discard", "failed" } );
      TEST_ASSERT( pool->statistics().borrowed == 0 );
      pool->reset_log_handler();
   }

   // LCOV_EXCL_START
   auto my_poll( tao::pq::socket_interest, std::optional< std::chrono::milliseconds > ) -> tao::pq::poll::status
   {
      std::unreachable();
   }
   // LCOV_EXCL_STOP

   void check_callback_getters( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      struct throwing_copy
      {
         throwing_copy() = default;
         throwing_copy( throwing_copy&& ) noexcept = default;
         throwing_copy( const throwing_copy& )
         {
            throw std::runtime_error( "unexpected callback copy" );
         }

         auto operator()( tao::pq::socket_interest, std::optional< std::chrono::milliseconds > ) const -> tao::pq::poll::status
         {
            return tao::pq::poll::status::again;
         }

         void operator()( const tao::pq::notification& ) const {}
      };

      // Checkout intentionally copies the pool default, so borrow before installing it.
      const auto conn = pool->connection();
      using poll_ref = const std::function< tao::pq::poll::callback >&;
      static_assert( std::is_same_v< decltype( pool->poll_callback() ), poll_ref > );
      static_assert( std::is_same_v< decltype( conn->poll_callback() ), poll_ref > );

      pool->set_poll_callback( throwing_copy{} );
      TEST_ASSERT( !pool->try_borrow_idle() );
      conn->set_poll_callback( throwing_copy{} );
      conn->set_notification_handler( throwing_copy{} );
      TEST_ASSERT( pool->poll_callback().target< throwing_copy >() );
      TEST_ASSERT( conn->poll_callback().target< throwing_copy >() );
      const auto handler = conn->notification_handler();
      TEST_ASSERT( handler && handler->target< throwing_copy >() );
   }

   void check_poll_ownership( const std::string& info )
   {
      using namespace tao::pq;
      const auto pool = connection_pool::create( info );
      const auto& default_poll = pool->poll_callback();
      auto once = [ first = true ]( auto, auto ) mutable {
         return std::exchange( first, false ) ? poll::status::readable : poll::status::timeout;
      };
      pool->set_poll_callback( once );
      const auto c = pool->connection();
      const auto& registered = c->poll_callback();
      const auto copy = c->poll_callback();

      // Only the test callable runs here. It ignores the socket.
      TEST_ASSERT( default_poll.target< decltype( once ) >() );
      TEST_ASSERT( default_poll( {}, std::chrono::milliseconds::zero() ) == poll::status::readable );
      TEST_ASSERT( registered( {}, std::chrono::milliseconds::zero() ) == poll::status::readable );
      TEST_ASSERT( c->poll_callback()( {}, std::chrono::milliseconds::zero() ) == poll::status::timeout );

      pool->reset_poll_callback();
      TEST_ASSERT( !default_poll.target< decltype( once ) >() );
      TEST_ASSERT( registered.target< decltype( once ) >() );
      c->reset_poll_callback();
      TEST_ASSERT( !registered.target< decltype( once ) >() );
      TEST_ASSERT( copy( {}, std::chrono::milliseconds::zero() ) == poll::status::readable );
   }

   void check_poll_reset( const std::string& info )
   {
      using namespace tao::pq;
      const auto pool = connection_pool::create( info );
      static_assert( noexcept( pool->poll_callback() ) );
      static_assert( noexcept( pool->set_poll_callback( {} ) ) );
      static_assert( noexcept( pool->reset_poll_callback() ) );

      const auto current = []( const auto& owner ) {
         const auto* target = owner.poll_callback().template target< poll::callback* >();
         TEST_ASSERT( target );
         return *target;
      };
      const auto builtin = current( *pool );
      pool->set_poll_callback( my_poll );
      pool->set_poll_callback( nullptr );
      TEST_ASSERT( current( *pool ) == builtin );
      auto c = pool->connection();
      const auto pid = c->backend_pid();
      TEST_ASSERT( current( *c ) == builtin );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );

      pool->set_poll_callback( my_poll );
      TEST_ASSERT( current( *c ) == builtin );
      c.reset();
      c = pool->connection();
      TEST_ASSERT( ( c->backend_pid() == pid ) && ( current( *c ) == &my_poll ) );
      c->set_poll_callback( {} );
      TEST_ASSERT( ( current( *c ) == builtin ) && ( current( *pool ) == &my_poll ) );
      c.reset();
      c = pool->connection();
      TEST_ASSERT( current( *c ) == &my_poll );
      const std::function< poll::callback > empty;
      pool->set_poll_callback( empty );
      TEST_ASSERT( ( current( *pool ) == builtin ) && ( current( *c ) == &my_poll ) );
      c.reset();

      std::weak_ptr< int > capture;
      {
         const auto state = std::make_shared< int >( 0 );
         capture = state;
         pool->set_poll_callback( [ state ]( auto, auto ) {
            ++*state;
            return poll::status::timeout;
         } );
      }
      // The checkout owns a copy of the callback until it too is reset.
      c = pool->connection();
      pool->set_poll_callback( {} );
      TEST_ASSERT( !capture.expired() && ( current( *pool ) == builtin ) );
      c->set_poll_callback( {} );
      TEST_ASSERT( capture.expired() && ( current( *c ) == builtin ) );
      c.reset();
      c = pool->connection();
      TEST_ASSERT( ( c->backend_pid() == pid ) && ( current( *c ) == builtin ) );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_callback_ownership( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      std::weak_ptr< int > captures;
      std::weak_ptr< tao::pq::log > logger;
      int backend = 0;
      {
         auto conn = pool->connection();
         backend = conn->execute( "SELECT pg_backend_pid()" ).as< int >();
         {
            const auto count = std::make_shared< int >( 0 );
            captures = count;
            conn->set_notification_handler( [ count ]( const auto& ) { ++*count; } );
            conn->set_notification_handler( "taopq_pool", [ count ]( const auto& ) { ++*count; } );
            conn->listen( "taopq_pool" );
            conn->set_notification_handler( "another_channel", [ count ]( const auto& ) { ++*count; } );
            conn->notify( "taopq_pool" );
            TEST_ASSERT( *count == 2 );
            conn->set_poll_callback( [ count, poll = conn->poll_callback() ]( auto interest, auto timeout ) {
               ++*count;
               return poll( interest, timeout );
            } );
            const auto log = std::make_shared< tao::pq::log >();
            logger = log;
            conn->set_log_handler( log );
         }
         const auto tr = conn->direct();
         conn.reset();
         TEST_ASSERT( !captures.expired() );
         TEST_ASSERT( !logger.expired() );
      }
      TEST_ASSERT( pool->statistics().idle == 1 );
      TEST_ASSERT( captures.expired() );
      TEST_ASSERT( logger.expired() );

      int received = 0;
      const auto conn = pool->connection();
      TEST_ASSERT( conn->execute( "SELECT pg_backend_pid()" ).as< int >() == backend );
      TEST_ASSERT( !conn->notification_handler() );
      TEST_ASSERT( !conn->notification_handler( "taopq_pool" ) );
      TEST_ASSERT( !conn->notification_handler( "another_channel" ) );
      TEST_ASSERT( !conn->log_handler() );
      conn->set_notification_handler( "taopq_pool", [ &received ]( const auto& ) { ++received; } );
      conn->notify( "taopq_pool" );
      TEST_ASSERT( received == 1 );
      conn->unlisten( "taopq_pool" );
   }

   template< typename T >
   void check_logger_accessors( T& owner )
   {
      using handler = std::shared_ptr< const tao::pq::log >;
      static_assert( std::is_same_v< decltype( &T::log_handler ), handler ( T::* )() const noexcept > );
      static_assert( std::is_same_v< decltype( &T::set_log_handler ), void ( T::* )( handler ) noexcept > );
      static_assert( std::is_same_v< decltype( &T::reset_log_handler ), void ( T::* )() noexcept > );

      static_assert( !std::is_assignable_v< decltype( ( owner.log_handler()->connection.flush.result ) ), std::nullptr_t > );
      static_assert( !std::is_assignable_v< decltype( ( owner.log_handler()->connection_pool.borrow ) ), std::nullptr_t > );

      TEST_ASSERT( !owner.log_handler() );
      auto first = std::make_shared< tao::pq::log >();
      const std::weak_ptr< tao::pq::log > original = first;
      owner.set_log_handler( first );
      TEST_ASSERT( first && ( owner.log_handler() == first ) );
      first.reset();
      auto snapshot = owner.log_handler();

      auto second = std::make_shared< const tao::pq::log >();
      const std::weak_ptr< const tao::pq::log > replacement = second;
      owner.set_log_handler( std::move( second ) );
      TEST_ASSERT( !second );
      TEST_ASSERT( !replacement.expired() && ( owner.log_handler() == replacement.lock() ) );
      owner.reset_log_handler();
      TEST_ASSERT( !owner.log_handler() && replacement.expired() );
      TEST_ASSERT( snapshot && ( snapshot == original.lock() ) );
      snapshot.reset();
      TEST_ASSERT( original.expired() );
   }

   void check_pool_logger( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      check_logger_accessors( *pool );
      check_logger_accessors( *pool->connection() );
      int queries = 0;
      int overrides = 0;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.result = [ &queries ]( auto&, int ) { ++queries; };
      pool->set_log_handler( log );
      TEST_ASSERT( pool->log_handler() == log );

      std::weak_ptr< tao::pq::log > borrower_log;
      {
         const auto conn = pool->connection();
         TEST_ASSERT( conn->log_handler() == log );
         conn->execute( "SELECT 1" );
         const auto local = std::make_shared< tao::pq::log >();
         local->connection.send_query.result = [ &overrides ]( auto&, int ) { ++overrides; };
         borrower_log = local;
         conn->set_log_handler( local );
         conn->execute( "SELECT 2" );
         TEST_ASSERT( pool->log_handler() == log );
      }
      TEST_ASSERT( borrower_log.expired() );
      TEST_ASSERT( pool->statistics().idle == 1 );
      pool->execute( "SELECT 3" );
      TEST_ASSERT( queries == 2 );
      TEST_ASSERT( overrides == 1 );

      {
         const auto conn = pool->connection();
         TEST_ASSERT( conn->log_handler() == log );
         auto replacement = *pool->log_handler();
         replacement.connection.send_query.result = [ &overrides ]( auto&, int ) { ++overrides; };
         pool->set_log_handler( std::make_shared< const tao::pq::log >( std::move( replacement ) ) );
         TEST_ASSERT( conn->log_handler() == log );
         TEST_ASSERT( conn->log_handler() != pool->log_handler() );
         pool->execute( "SELECT 4" );
         TEST_ASSERT( overrides == 2 );
         pool->reset_log_handler();
         TEST_ASSERT( !pool->log_handler() );
         TEST_ASSERT( !pool->connection()->log_handler() );
         conn->execute( "SELECT 4" );
         TEST_ASSERT( queries == 3 );
      }
      TEST_ASSERT( !pool->connection()->log_handler() );
      pool->execute( "SELECT 5" );
      TEST_ASSERT( queries == 3 );
   }

   void check_ownership( const std::string& info )
   {
      auto pool = tao::pq::connection_pool::create( info );
      auto conn = pool->connection();
      const std::weak_ptr borrowing = conn;
      {
         const auto copy = conn;
         conn.reset();
         check_counts( *pool, 0, 1 );
         TEST_ASSERT( copy->execute( "SELECT 42" ).as< int >() == 42 );
      }
      TEST_ASSERT( borrowing.expired() );
      check_counts( *pool, 1, 0 );

      {
         auto transaction = pool->connection()->transaction();
         const auto saved = transaction->connection();
         transaction->rollback();
         TEST_ASSERT( !transaction->connection() );
         transaction.reset();
         check_counts( *pool, 0, 1 );
         TEST_ASSERT( saved->execute( "SELECT 42" ).as< int >() == 42 );
      }
      check_counts( *pool, 1, 0 );

      const auto tr = pool->connection()->transaction();
      TEST_ASSERT( borrowing.expired() );
      check_counts( *pool, 0, 1 );
      const std::weak_ptr owner = pool;
      pool.reset();
      TEST_ASSERT( owner.expired() );
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
      tr->commit();
   }

   void check_session_reuse( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      using namespace std::chrono_literals;
      pool->set_timeout( 30s );
      const auto statement = [ & ] {
         const auto conn = pool->connection();
         TEST_ASSERT( conn->timeout() == 30s );
         conn->reset_timeout();
         conn->execute( "CREATE TEMP TABLE pool_data AS SELECT 42 AS value" );
         // Set the current role explicitly without requiring a second database role.
         conn->execute( "SELECT set_config('role', current_user, false)" );
         conn->execute( "SET search_path TO pg_temp" );
         TEST_ASSERT( conn->execute( "SELECT pg_try_advisory_lock(pg_backend_pid(), 42)" ).as< bool >() );
         return conn->prepare( "pool_query", "SELECT value FROM pool_data" );
      }();
      TEST_ASSERT( pool->statistics().idle == 1 );

      {
         const auto conn = pool->connection();
         TEST_ASSERT( conn->timeout() == 30s );
         TEST_ASSERT( conn->execute( statement ).as< int >() == 42 );
         TEST_ASSERT( conn->execute( "SELECT current_setting('role') = current_user" ).as< bool >() );
         TEST_ASSERT( conn->execute( "SELECT pg_advisory_unlock(pg_backend_pid(), 42)" ).as< bool >() );
         const auto tr = conn->transaction();
         tr->execute( "SET LOCAL search_path TO pg_catalog" );
         TEST_ASSERT( tr->execute( "SHOW search_path" ).as< std::string >() == "pg_catalog" );
         tr->commit();
      }
      TEST_ASSERT( pool->execute( "SHOW search_path" ).as< std::string >() == "pg_temp" );
   }

   void check_transaction_discard( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      // Raw SQL leaves the server transaction open after the direct object goes away.
      pool->execute( "BEGIN" );
      check_counts( *pool, 0, 0 );
      {
         const auto conn = pool->connection();
         conn->execute( "BEGIN" );
         TEST_THROWS( conn->execute( "SELECT 1 / 0" ) );
         TEST_ASSERT( conn->transaction_status() == tao::pq::transaction_status::error );
      }
      check_counts( *pool, 0, 0 );
      TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( pool->statistics().idle == 1 );
   }

   void check_explicit_checkout( const std::string& info )
   {
      using namespace std::chrono_literals;
      using namespace tao::pq::literals;
      int initialized = 0;
      bool valid = true;
      std::vector< std::string > events;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.create.before = [ & ]( const auto& ) { events.emplace_back( "create" ); };
      log->connection_pool.create.result = [ & ]( const auto& source, const auto& ) {
         TEST_ASSERT( source.statistics().creating == 1 );
         events.emplace_back( "created" );
      };
      log->connection_pool.borrow = [ & ]( const auto&, const auto& ) { events.emplace_back( "borrow" ); };
      log->connection_pool.release = [ & ]( const auto&, const auto& ) { events.emplace_back( "release" ); };
      log->connection_pool.discard = [ & ]( const auto&, const auto& ) { events.emplace_back( "discard" ); };
      tao::pq::connection_pool_options options;
      options.max_connections = 2;
      options.validate = [ & ]( const auto& ) { return valid; };
      options.initialize = [ & ]( tao::pq::connection& c ) {
         TEST_ASSERT( c.timeout() == 30s );
         TEST_ASSERT( c.log_handler() == log );
         c.prepare( "answer", "SELECT 42" );
         c.set_notification_handler( []( const auto& ) {} );
         ++initialized;
      };
      const auto pool = tao::pq::connection_pool::create( info, options );
      pool->set_timeout( 30s );
      pool->set_log_handler( log );
      TEST_ASSERT( !pool->try_borrow_idle() );
      TEST_ASSERT( events.empty() );
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( !pool->add_connection() );
      TEST_ASSERT( initialized == 2 );
      check_counts( *pool, 2, 0 );
      TEST_ASSERT( events == std::vector< std::string >{ "create", "created", "create", "created" } );
      events.clear();

      pool->set_timeout( 15s );
      {
         const auto first = pool->try_borrow_idle();
         const auto second = pool->try_borrow_idle();
         TEST_ASSERT( first && second && ( first != second ) );
         TEST_ASSERT( first->timeout() == 15s );
         TEST_ASSERT( !first->notification_handler() );
         TEST_ASSERT( first->execute( "answer"_prepared ).as< int >() == 42 );
         TEST_ASSERT( second->execute( "answer"_prepared ).as< int >() == 42 );
         TEST_ASSERT( !pool->try_borrow_idle() );
         TEST_ASSERT( !pool->add_connection() );
         TEST_ASSERT( pool->statistics().borrowed == 2 );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "borrow", "borrow", "release", "release" } );
      events.clear();
      valid = false;
      TEST_ASSERT( !pool->try_borrow_idle() );
      TEST_ASSERT( events == std::vector< std::string >{ "discard", "discard" } );
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( initialized == 2 );
   }

   void check_add_failures( const std::string& info )
   {
      tao::pq::connection_pool_options options;
      options.max_connections = 1;
      bool fail = true;
      options.initialize = [ & ]( auto& ) {
         if( fail ) {
            throw std::logic_error( "initializer failed" );
         }
      };
      bool valid = false;
      options.validate = [ & ]( const auto& ) { return valid; };
      const auto pool = tao::pq::connection_pool::create( info, options );
      int failures = 0;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.create_failed = [ & ]( const auto& source ) {
         TEST_ASSERT( std::current_exception() );
         TEST_ASSERT( source.statistics().total() == 0 );
         ++failures;
      };
      pool->set_log_handler( log );
      const auto failing = pool_type::create( invalid_info, options );
      failing->set_log_handler( log );
      TEST_THROWS( failing->add_connection() );
      try {
         std::ignore = pool->add_connection();
         TEST_FAILED;
      }
      catch( const std::logic_error& e ) {
         TEST_ASSERT( std::string( e.what() ) == "initializer failed" );
      }
      fail = false;
      TEST_THROWS( pool->add_connection() );
      valid = true;
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( !pool->add_connection() );
      TEST_ASSERT( failures == 3 );
      TEST_ASSERT( pool->statistics().idle == 1 );
   }

   void check_add_reservation( const std::string& info )
   {
      std::latch started( 1 );
      std::latch resume( 1 );
      const auto main_thread = std::this_thread::get_id();
      tao::pq::connection_pool_options options;
      options.max_idle_connections = 1;
      options.initialize = [ & ]( auto& ) {
         if( std::this_thread::get_id() != main_thread ) {
            started.count_down();
            resume.wait();
         }
      };
      const auto pool = tao::pq::connection_pool::create( info, options );
      auto held = pool->connection();
      // Use async for these workers because Apple's libc++ on macOS 15 lacks std::jthread.
      auto worker = std::async( std::launch::async, [ & ] { TEST_ASSERT( pool->add_connection() ); } );
      started.wait();
      TEST_ASSERT( pool->statistics().creating == 1 );
      TEST_ASSERT( !pool->try_borrow_idle() );
      TEST_ASSERT( !pool->add_connection() );
      held.reset();
      TEST_ASSERT( pool->statistics().idle == 0 );
      resume.count_down();
      worker.get();
      const auto added = pool->statistics();
      TEST_ASSERT( ( added.idle == 1 ) && ( added.total() == 1 ) );
      TEST_ASSERT( !pool->add_connection() );
      TEST_ASSERT( pool->try_borrow_idle() );
   }

   void check_limits( const std::string& info )
   {
      const auto invalid = [ & ]( const tao::pq::connection_pool_options& options ) {
         try {
            std::ignore = pool_type::create( info, options );
            TEST_FAILED;
         }
         catch( const std::invalid_argument& ) {
         }
      };
      invalid( { .max_connections = 0 } );
      invalid( { .max_connections = 1, .max_idle_connections = 2 } );

      const auto pool = pool_type::create( info, { .max_connections = 1, .max_idle_connections = 1 } );
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.create.before = []( const auto& ) { TEST_FAILED; };
      log->connection_pool.create_failed = []( const auto& ) { TEST_FAILED; };
      {
         const auto tr = pool->connection()->transaction();
         pool->set_log_handler( log );
         check_exhausted( [ & ] { pool->execute( "SELECT 1" ); } );
         TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
         tr->commit();
      }
      TEST_ASSERT( pool->execute( "SELECT 2" ).as< int >() == 2 );
      pool->reset_log_handler();

      const auto no_idle = pool_type::create( info, { .max_idle_connections = 0 } );
      TEST_ASSERT( !no_idle->add_connection() );
      int discarded = 0;
      const auto discard_log = std::make_shared< tao::pq::log >();
      discard_log->connection_pool.discard = [ & ]( const auto& source, const auto& ) {
         TEST_ASSERT( source.statistics().processing == 1 );
         ++discarded;
      };
      no_idle->set_log_handler( discard_log );
      auto first = no_idle->connection();
      auto second = no_idle->connection();
      TEST_ASSERT( no_idle->statistics().borrowed == 2 );
      first.reset();
      second.reset();
      TEST_ASSERT( discarded == 2 );
      TEST_ASSERT( no_idle->statistics().total() == 0 );
      no_idle->reset_log_handler();
   }

   void check_cleanup_limit( const std::string& info )
   {
      // Pause cleanup while another borrower fills the last idle slot.
      std::latch checking( 1 );
      std::latch resume( 1 );
      const auto main_thread = std::this_thread::get_id();
      const auto validate = [ & ]( const auto& ) {
         if( std::this_thread::get_id() != main_thread ) {
            checking.count_down();
            resume.wait();
         }
         return true;
      };
      const auto pool = tao::pq::connection_pool::create( info, { .validate = validate, .max_connections = 2, .max_idle_connections = 1 } );
      auto held = pool->connection();
      TEST_ASSERT( pool->connection() );
      auto cleanup = std::async( std::launch::async, [ & ] { pool->erase_invalid(); } );
      checking.wait();
      TEST_ASSERT( pool->statistics().processing == 1 );
      check_exhausted( [ & ] { std::ignore = pool->connection(); } );
      held.reset();
      TEST_ASSERT( pool->statistics().idle == 1 );
      resume.count_down();
      cleanup.get();
      const auto cleaned = pool->statistics();
      TEST_ASSERT( ( cleaned.idle == 1 ) && ( cleaned.total() == 1 ) );

      held = pool->connection();
      TEST_ASSERT( pool->connection() );
      held.reset();
      const auto returned = pool->statistics();
      TEST_ASSERT( ( returned.idle == 1 ) && ( returned.total() == 1 ) );
   }

   void check_cleanup_wakeup( const std::string& info )
   {
      const auto check = [ & ]( const std::size_t count, const auto& request, const int expected = 1 ) {
         std::latch checking( static_cast< std::ptrdiff_t >( count ) );
         std::latch resume( 1 );
         std::atomic< bool > pause = false;
         const auto validate = [ & ]( const auto& ) {
            if( pause ) {
               checking.count_down();
               resume.wait();
            }
            return true;
         };
         std::atomic< int > changes = 0;
         const auto pool = tao::pq::connection_pool::create( info, { .validate = validate, .max_connections = count, .on_change = [ & ] { ++changes; } } );
         for( std::size_t i = 0; i < count; ++i ) {
            TEST_ASSERT( pool->add_connection() );
         }
         changes = 0;

         // Each cleanup holds one idle connection while the caller checks the pool.
         pause = true;
         std::vector< std::future< void > > workers;
         workers.reserve( count );
         try {
            for( std::size_t i = 0; i < count; ++i ) {
               workers.push_back( std::async( std::launch::async, [ & ] { pool->erase_invalid(); } ) );
            }
            checking.wait();
            TEST_ASSERT( pool->statistics().processing == count );
            request( *pool );
            TEST_ASSERT( changes == 0 );
         }
         catch( ... ) {
            pause = false;
            resume.count_down();
            throw;
         }
         pause = false;
         resume.count_down();
         for( auto& worker : workers ) {
            worker.get();
         }
         TEST_ASSERT( changes == expected );
         TEST_ASSERT( pool->statistics().idle == count );

         // A maintenance worker must not wake itself on its next pass.
         pool->erase_invalid();
         TEST_ASSERT( changes == expected );
         TEST_ASSERT( pool->try_borrow_idle() );
      };

      check( 1, []( auto& pool ) { check_exhausted( [ & ] { std::ignore = pool.connection(); } ); } );
      check( 1, []( auto& pool ) { check_exhausted( [ & ] { std::ignore = pool.connection_start(); } ); } );
      check( 1, []( auto& pool ) { TEST_ASSERT( !pool.try_borrow_idle() ); } );
      check( 1, []( auto& pool ) {
         TEST_ASSERT( pool.statistics().idle == 0 );
         TEST_ASSERT( !pool.add_connection() ); }, 0 );
      check( 2, []( auto& pool ) {
         check_exhausted( [ & ] { std::ignore = pool.connection_start(); } );
         TEST_ASSERT( !pool.try_borrow_idle() );
      } );
   }

   void check_maintenance( const std::string& info )
   {
      using snapshot_type = tao::pq::connection_pool_snapshot;
      static_assert( std::is_same_v< decltype( std::declval< const tao::pq::connection_pool& >().snapshot() ), snapshot_type > );
      std::weak_ptr< tao::pq::connection_pool > owner;
      std::vector< snapshot_type > changes;
      bool valid = true;
      int checks = 0;
      tao::pq::connection_pool_options options;
      options.max_connections = 2;
      options.validate = [ & ]( const auto& ) {
         ++checks;
         return valid;
      };
      options.on_change = [ & ] {
         const auto pool = owner.lock();
         TEST_ASSERT( pool );
         const auto& state = changes.emplace_back( pool->snapshot() );
         TEST_ASSERT( state.statistics.total() == pool->statistics().total() );
         TEST_ASSERT( ( state.statistics.creating == 0 ) && ( state.statistics.processing == 0 ) );
         TEST_ASSERT( state.statistics.idle == state.idle_created_at.size() );
      };
      const auto pool = tao::pq::connection_pool::create( info, options );
      owner = pool;
      TEST_ASSERT( !pool->try_borrow_idle() );
      pool->erase_invalid();
      TEST_ASSERT( changes.empty() );

      auto first = pool->connection();
      const auto t1 = first->created_at();
      TEST_ASSERT( ( changes.size() == 1 ) && ( changes.back().statistics.borrowed == 1 ) );
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( ( changes.size() == 2 ) && ( changes.back().statistics.idle == 1 ) );
      pool->erase_invalid();
      TEST_ASSERT( changes.size() == 2 );
      auto second = pool->try_borrow_idle();
      TEST_ASSERT( second );
      const auto t2 = second->created_at();
      TEST_ASSERT( ( changes.size() == 3 ) && ( changes.back().statistics.borrowed == 2 ) );
      TEST_ASSERT( changes.back().idle_created_at.empty() );
      TEST_ASSERT( !pool->add_connection() );
      check_exhausted( [ & ] { std::ignore = pool->connection(); } );
      TEST_ASSERT( changes.size() == 3 );

      first.reset();
      TEST_ASSERT( ( changes.size() == 4 ) && ( changes.back().idle_created_at == std::vector{ t1 } ) );
      second.reset();
      TEST_ASSERT( ( changes.size() == 5 ) && ( changes.back().statistics.idle == 2 ) );
      pool->erase_invalid();
      TEST_ASSERT( changes.size() == 5 );
      const auto before = checks;
      const auto saved = pool->snapshot();
      TEST_ASSERT( std::ranges::is_permutation( saved.idle_created_at, std::vector{ t1, t2 } ) );
      TEST_ASSERT( ( checks == before ) && ( changes.size() == 5 ) );

      valid = false;
      pool->erase_invalid();
      TEST_ASSERT( ( changes.size() > 5 ) && ( changes.back().statistics.total() == 0 ) );
      TEST_ASSERT( pool->snapshot().idle_created_at.empty() );
      TEST_ASSERT( ( saved.statistics.idle == 2 ) && ( saved.idle_created_at.size() == 2 ) );
      valid = true;
      TEST_ASSERT( pool->add_connection() );
      changes.clear();
      valid = false;
      TEST_ASSERT( !pool->try_borrow_idle() );
      TEST_ASSERT( ( changes.size() == 1 ) && ( changes.back().statistics.total() == 0 ) );
   }

   void check_maintenance_lifetime( const std::string& info )
   {
      std::shared_ptr< pool_type > pool;
      std::weak_ptr< pool_type > weak;
      const auto release = [ & ] {
         pool.reset();
         TEST_ASSERT( !weak.expired() );
      };

      {
         bool notified = false;
         const auto on_change = [ & ] {
            TEST_ASSERT( !weak.expired() && ( weak.lock()->statistics().idle == 1 ) );
            notified = true;
         };
         pool = pool_type::create( info, { .on_change = on_change } );
         weak = pool;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection_pool.create.before = [ & ]( const auto& ) { release(); };
         pool->set_log_handler( log );
         TEST_ASSERT( pool->add_connection() );
         TEST_ASSERT( notified && weak.expired() );
      }

      {
         // Failure logging follows the notification of released capacity.
         bool failed = false;
         pool = pool_type::create( invalid_info, { .on_change = release } );
         weak = pool;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection_pool.create_failed = [ & ]( const auto& owner ) {
            TEST_ASSERT( !weak.expired() && ( owner.statistics().total() == 0 ) );
            failed = true;
         };
         pool->set_log_handler( log );
         try {
            std::ignore = pool->add_connection();
            TEST_FAILED;
         }
         catch( const tao::pq::connection_error& ) {
            TEST_ASSERT( failed && weak.expired() );
         }
      }

      enum class phase
      {
         validation,
         discard,
         notification
      };
      for( const auto when : { phase::validation, phase::discard, phase::notification } ) {
         bool erasing = false;
         bool notified = false;
         const auto validate = [ & ]( const auto& ) {
            if( erasing && ( when == phase::validation ) ) {
               release();
            }
            return !erasing;
         };
         const auto on_change = [ & ] {
            if( erasing ) {
               if( when == phase::notification ) {
                  release();
               }
               TEST_ASSERT( !weak.expired() && ( weak.lock()->statistics().total() == 0 ) );
               notified = true;
            }
         };
         pool = pool_type::create( info, { .validate = validate, .on_change = on_change } );
         weak = pool;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection_pool.discard = [ & ]( const auto&, const auto& ) {
            if( when == phase::discard ) {
               release();
            }
         };
         pool->set_log_handler( log );
         TEST_ASSERT( pool->add_connection() );
         erasing = true;
         pool->erase_invalid();
         TEST_ASSERT( notified && weak.expired() );
      }
   }

   void check_change_failures( const std::string& info )
   {
      int calls = 0;
      int logged = 0;
      tao::pq::connection_pool_options options;
      options.max_connections = 1;
      options.on_change = [ & ] {
         ++calls;
         throw std::logic_error( "maintenance failed" );
      };
      const auto pool = tao::pq::connection_pool::create( info, options );
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.on_change_failed = [ & ]( const auto& source ) {
         const auto stats = source.statistics();
         TEST_ASSERT( stats.creating == 0 );
         TEST_ASSERT( stats.processing == 0 );
         try {
            std::rethrow_exception( std::current_exception() );
         }
         catch( const std::logic_error& e ) {
            TEST_ASSERT( std::string( e.what() ) == "maintenance failed" );
            ++logged;
         }
         throw std::runtime_error( "logging failed" );
      };
      pool->set_log_handler( log );
      const auto failing = pool_type::create( invalid_info, options );
      failing->set_log_handler( log );
      try {
         std::ignore = failing->add_connection();
         TEST_FAILED;
      }
      catch( const tao::pq::connection_error& ) {
      }
      TEST_ASSERT( ( calls == 1 ) && ( logged == 1 ) );
      TEST_THROWS( failing->connection() );
      TEST_ASSERT( ( calls == 2 ) && ( logged == 2 ) );
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( ( calls == 3 ) && ( logged == 3 ) );
      auto conn = pool->try_borrow_idle();
      TEST_ASSERT( conn && ( calls == 4 ) && ( logged == 4 ) );
      conn->execute( "BEGIN" );
      conn.reset();
      TEST_ASSERT( ( pool->statistics().idle == 0 ) && ( calls == 5 ) && ( logged == 5 ) );
      pool->reset_log_handler();
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( ( calls == 6 ) && ( logged == 5 ) );
   }

   void check_statistics( const std::string& info )
   {
      static_assert( std::is_same_v< decltype( &pool_type::statistics ), tao::pq::connection_pool_statistics ( pool_type::* )() const noexcept > );
      std::latch started( 2 );
      std::latch resume( 1 );
      bool pause = false;
      tao::pq::connection_pool_options options;
      options.max_connections = 4;
      options.initialize = [ & ]( auto& ) {
         if( pause ) {
            started.count_down();
            resume.wait();
         }
      };
      const auto pool = pool_type::create( info, options );
      const auto check = [ & ]( std::size_t idle, std::size_t borrowed, std::size_t creating, std::size_t processing ) {
         const auto state = pool->snapshot();
         TEST_ASSERT( state.idle_created_at.size() == idle );
         for( const auto& stats : { pool->statistics(), state.statistics } ) {
            TEST_ASSERT( stats.idle == idle );
            TEST_ASSERT( stats.borrowed == borrowed );
            TEST_ASSERT( stats.creating == creating );
            TEST_ASSERT( stats.processing == processing );
            TEST_ASSERT( stats.total() == ( idle + borrowed + creating + processing ) );
         }
      };

      check( 0, 0, 0, 0 );
      auto first = pool->connection();
      auto second = pool->connection();
      const auto snapshot = pool->statistics();
      pause = true;
      const auto borrow = [ & ] { std::ignore = pool->connection(); };
      auto worker1 = std::async( std::launch::async, borrow );
      auto worker2 = std::async( std::launch::async, borrow );
      started.wait();
      pause = false;
      check_exhausted( [ & ] { std::ignore = pool->connection(); } );
      TEST_ASSERT( !pool->add_connection() );
      check( 0, 2, 2, 0 );
      auto shared = first;
      check( 0, 2, 2, 0 );
      first.reset();
      check( 0, 2, 2, 0 );
      shared.reset();
      check( 1, 1, 2, 0 );
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.release = [ & ]( const auto&, const auto& ) { check( 1, 0, 2, 1 ); };
      log->connection_pool.discard = log->connection_pool.release;
      pool->set_log_handler( log );
      second->execute( "BEGIN" );
      second.reset();
      pool->reset_log_handler();
      check( 1, 0, 2, 0 );
      pool->erase_invalid();
      check( 1, 0, 2, 0 );
      resume.count_down();
      worker1.get();
      worker2.get();
      check( 3, 0, 0, 0 );
      TEST_ASSERT( ( snapshot.borrowed == 2 ) && ( snapshot.total() == 2 ) );
   }

   template< typename Pool >
   concept can_attach = requires( std::shared_ptr< tao::pq::connection > c, std::shared_ptr< Pool > pool ) {
      Pool::attach( c, pool );
   };

   template< typename Pool >
   concept can_detach = requires( std::shared_ptr< tao::pq::connection > c ) {
      Pool::detach( c );
   };

   static_assert( !can_attach< tao::pq::connection_pool > );
   static_assert( !can_detach< tao::pq::connection_pool > );
   static_assert( std::is_same_v< decltype( &tao::pq::connection::discard_on_return ), void ( tao::pq::connection::* )() noexcept > );

   void check_discard_on_return( const std::string& info )
   {
      int initialized = 0;
      int validated = 0;
      std::vector< std::string > events;
      tao::pq::connection_pool_options options;
      options.max_connections = 1;
      options.initialize = [ & ]( auto& ) { ++initialized; };
      options.validate = [ & ]( const auto& ) {
         ++validated;
         return true;
      };
      options.on_change = [ & ] { events.emplace_back( "change" ); };
      const auto pool = tao::pq::connection_pool::create( info, options );
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.release = [ & ]( const auto& source, const auto& ) {
         TEST_ASSERT( source.statistics().processing == 1 );
         events.emplace_back( "release" );
      };
      log->connection_pool.discard = [ & ]( const auto& source, const auto& ) {
         TEST_ASSERT( source.statistics().total() == 1 );
         events.emplace_back( "discard" );
      };
      pool->set_log_handler( log );

      auto conn = pool->connection();
      events.clear();
      auto copy = conn;
      conn->discard_on_return();
      conn.reset();
      copy->discard_on_return();
      TEST_ASSERT( copy->execute( "SELECT 42" ).as< int >() == 42 );
      const auto tr = copy->transaction();
      copy.reset();
      TEST_ASSERT( pool->statistics().borrowed == 1 );
      TEST_ASSERT( !pool->try_borrow_idle() );
      TEST_ASSERT( !pool->add_connection() );
      check_exhausted( [ & ] { std::ignore = pool->connection(); } );
      TEST_ASSERT( events.empty() );
      TEST_ASSERT( tr->execute( "SELECT 43" ).as< int >() == 43 );
      tr->commit();

      TEST_ASSERT( events == std::vector< std::string >{ "release", "discard", "change" } );
      TEST_ASSERT( validated == 1 );
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( !pool->try_borrow_idle() );
      TEST_ASSERT( pool->add_connection() );
      TEST_ASSERT( initialized == 2 );
      TEST_ASSERT( pool->try_borrow_idle() );
      TEST_ASSERT( pool->statistics().idle == 1 );

      try {
         const auto borrowed = pool->connection();
         borrowed->discard_on_return();
         borrowed->execute( "SELECT 1 / 0" );
         TEST_FAILED;
      }
      catch( const tao::pq::division_by_zero& ) {
      }
      TEST_ASSERT( pool->statistics().total() == 0 );

      const auto direct = tao::pq::connection::create( info );
      direct->discard_on_return();
      TEST_ASSERT( direct->execute( "SELECT 44" ).as< int >() == 44 );
   }

   void check_concurrent_timeout( const std::string& info )
   {
      using namespace std::chrono_literals;
      std::latch starting( 1 );
      std::latch resume( 1 );
      const auto log = std::make_shared< tao::pq::log >();
      log->connection_pool.create.before = [ & ]( const auto& ) {
         starting.count_down();
         resume.wait();
      };
      std::optional< std::chrono::milliseconds > initialized;
      const auto pool = pool_type::create( info, { .initialize = [ & ]( const auto& c ) { initialized = c.timeout(); } } );
      pool->set_log_handler( log );
      pool->set_timeout( 5s );
      auto adding = std::async( std::launch::async, [ & ] { return pool->add_connection(); } );
      starting.wait();
      pool->set_timeout( 2s );
      resume.count_down();
      TEST_ASSERT( adding.get() );
      TEST_ASSERT( initialized == 5s );
      pool->reset_log_handler();
      {
         const auto c = pool->try_borrow_idle();
         pool->reset_timeout();
         TEST_ASSERT( c && ( c->timeout() == 2s ) );
      }
      TEST_ASSERT( !pool->connection()->timeout() );

      std::latch ready( 2 );
      auto updating = std::async( std::launch::async, [ & ] {
         ready.arrive_and_wait();
         for( int i = 0; i < 1000; ++i ) {
            pool->set_timeout( 3s );
            pool->reset_timeout();
         }
      } );
      ready.arrive_and_wait();
      for( int i = 0; i < 100; ++i ) {
         const auto timeout = pool->timeout();
         const auto borrowed = pool->connection()->timeout();
         TEST_ASSERT( !timeout || ( timeout == 3s ) );
         TEST_ASSERT( !borrowed || ( borrowed == 3s ) );
      }
      updating.get();
      TEST_ASSERT( !pool->timeout() );
   }

   void check_thread_handoff( const std::string& info )
   {
      const auto pool = tao::pq::connection_pool::create( info );
      auto first = pool->connection();
      const auto second = pool->connection();
      const auto pid = first->execute( "SELECT pg_backend_pid()" ).as< int >();
      TEST_ASSERT( pid != second->backend_pid() );

      // Each thread has exclusive access to its own checkout until get() returns.
      std::latch ready( 2 );
      auto worker = std::async( std::launch::async, [ c = std::move( first ), &ready ] {
         ready.arrive_and_wait();
         TEST_ASSERT( c->execute( "SELECT 21 * 2" ).as< int >() == 42 );
         return c;
      } );
      ready.arrive_and_wait();
      const auto second_result = second->execute( "SELECT 21 + 2" ).as< int >();
      // TEST_ASSERT writes to the same stream as the worker's assertion.
      first = worker.get();
      TEST_ASSERT( second_result == 23 );
      TEST_ASSERT( first->execute( "SELECT pg_backend_pid()" ).as< int >() == pid );
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();

      check_thread_handoff( connection_string );
      check_concurrent_timeout( connection_string );
      check_lifecycle( connection_string );
      check_initialization( connection_string );
      check_initialization_failures( connection_string );
      check_client_encoding( connection_string );
      check_nonblocking_mode( connection_string );
      check_validation( connection_string );
      check_validation_failures( connection_string );
      check_callback_getters( tao::pq::connection_pool::create( connection_string ) );
      check_poll_ownership( connection_string );
      check_poll_reset( connection_string );
      check_pool_logger( tao::pq::connection_pool::create( connection_string ) );
      check_ownership( connection_string );
      check_session_reuse( tao::pq::connection_pool::create( connection_string ) );
      check_transaction_discard( tao::pq::connection_pool::create( connection_string ) );
      check_explicit_checkout( connection_string );
      check_add_failures( connection_string );
      check_add_reservation( connection_string );
      check_limits( connection_string );
      check_cleanup_limit( connection_string );
      check_cleanup_wakeup( connection_string );
      check_maintenance( connection_string );
      check_maintenance_lifetime( connection_string );
      check_change_failures( connection_string );
      check_statistics( connection_string );
      check_discard_on_return( connection_string );

      const auto pool = tao::pq::connection_pool::create( connection_string, { .max_connections = 4 } );

      check_counts( *pool, 0, 0 );

      check_callback_ownership( pool );
      TEST_ASSERT( pool->connection() );

      check_counts( *pool, 1, 0 );

      TEST_ASSERT( pool->connection()->execute( "SELECT 1" ).as< int >() == 1 );

      check_counts( *pool, 1, 0 );

      {
         const auto conn = pool->connection();
         TEST_ASSERT( pool->connection() );
         TEST_ASSERT( conn->execute( "SELECT 2" ).as< int >() == 2 );

         check_counts( *pool, 1, 1 );

         const auto pool2 = tao::pq::connection_pool::create( connection_string );
         TEST_ASSERT( pool->connection()->execute( "SELECT 3" ).as< int >() == 3 );
         TEST_ASSERT( pool2->connection()->execute( "SELECT 4" ).as< int >() == 4 );
         TEST_ASSERT( conn->execute( "SELECT 5" ).as< int >() == 5 );
         TEST_ASSERT( pool2->connection()->execute( "SELECT 6" ).as< int >() == 6 );
      }

      check_counts( *pool, 2, 0 );
      {
         [[maybe_unused]] const auto c0 = pool->connection();
         [[maybe_unused]] const auto c1 = pool->connection();
         check_counts( *pool, 0, 2 );
         {
            [[maybe_unused]] const auto c2 = pool->connection();
            [[maybe_unused]] const auto c3 = pool->connection();
            check_counts( *pool, 0, 4 );

            TEST_THROWS( pool->connection() );

            check_counts( *pool, 0, 4 );
         }
         check_counts( *pool, 2, 2 );
      }
      check_counts( *pool, 4, 0 );

      {
         using callback_t = tao::pq::poll::callback*;

         const auto old_cb = *pool->poll_callback().target< callback_t >();
         TEST_ASSERT( old_cb != nullptr );
         TEST_ASSERT( *pool->poll_callback().target< callback_t >() != &my_poll );
         TEST_ASSERT( *pool->connection()->poll_callback().target< callback_t >() != &my_poll );
         pool->set_poll_callback( my_poll );
         TEST_ASSERT( *pool->poll_callback().target< callback_t >() == &my_poll );
         TEST_ASSERT( *pool->connection()->poll_callback().target< callback_t >() == &my_poll );
         pool->reset_poll_callback();
         TEST_ASSERT( *pool->poll_callback().target< callback_t >() == old_cb );
         TEST_ASSERT( *pool->connection()->poll_callback().target< callback_t >() == old_cb );
      }

      using namespace std::chrono_literals;
      pool->set_timeout( 100ms );
      TEST_THROWS( pool->execute( "SELECT pg_sleep( .5 )" ) );

      pool->reset_timeout();
      TEST_EXECUTE( pool->execute( "SELECT pg_sleep( .5 )" ) );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
