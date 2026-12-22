// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   class limited_connection_pool
      : public tao::pq::connection_pool
   {
      struct guard
      {
         std::atomic< std::size_t >& m_counter;

         explicit guard( std::atomic< std::size_t >& counter ) noexcept
            : m_counter( counter )
         {
            ++m_counter;
         }

         guard( const guard& ) = delete;
         guard( guard&& ) = delete;
         void operator=( const guard& ) = delete;
         void operator=( guard&& ) = delete;

         ~guard()
         {
            --m_counter;
         }
      };

      mutable std::atomic< std::size_t > m_creating = 0;

      using tao::pq::connection_pool::connection_pool;

      [[nodiscard]] auto v_create() const -> std::unique_ptr< tao::pq::connection > override
      {
         if( attached() >= 4 || ( m_creating.load() > 2 ) ) {
            throw std::runtime_error( "connection limit reached" );
         }
         const guard g( m_creating );
         return connection_pool::v_create();
      }
   };

   class test_connection_pool final
      : public tao::pq::connection_pool
   {
      using tao::pq::connection_pool::connection_pool;

      [[nodiscard]] auto v_create() const -> std::unique_ptr< tao::pq::connection > override
      {
         if( fail_creation ) {
            throw std::runtime_error( "creation failed" );
         }
         return connection_pool::v_create();
      }

      [[nodiscard]] auto v_is_valid( tao::pq::connection& c ) const noexcept -> bool override
      {
         return valid && connection_pool::v_is_valid( c );
      }

   public:
      bool valid = true;
      bool fail_creation = false;
   };

   void check_lifecycle( const std::shared_ptr< test_connection_pool >& pool )
   {
      std::vector< std::string > events;
      const auto log = std::make_shared< tao::pq::log >();
      auto& hooks = log->connection_pool;
      const auto record = [ & ]( const char* event ) {
         return [ &, event ]( const tao::pq::connection_pool& source, const tao::pq::connection& c ) {
            TEST_ASSERT( &source == pool.get() );
            TEST_ASSERT( source.log_handler() == log );
            TEST_ASSERT( source.empty() );
            TEST_ASSERT( c.is_open() );
            events.emplace_back( event );
            throw std::logic_error( "logging failed" );
         };
      };
      hooks.create.before = [ & ]( const auto& source ) {
         TEST_ASSERT( source.attached() == 0 );
         events.emplace_back( "create" );
         throw std::logic_error( "logging failed" );
      };
      hooks.create.result = record( "created" );
      hooks.create_failed = [ & ]( const auto& ) {
         TEST_ASSERT( std::current_exception() );
         events.emplace_back( "failed" );
         throw std::logic_error( "logging failed" );
      };
      hooks.borrow = record( "borrow" );
      hooks.release = record( "release" );
      hooks.discard = record( "discard" );
      pool->set_log_handler( log );

      pool->fail_creation = true;
      try {
         std::ignore = pool->connection();
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string( e.what() ) == "creation failed" );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "create", "failed" } );
      pool->fail_creation = false;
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
      pool->valid = false;
      pool->erase_invalid();
      TEST_ASSERT( events == std::vector< std::string >{ "discard" } );
      pool->valid = true;
      TEST_ASSERT( pool->connection() );
      events.clear();
      pool->valid = false;
      {
         const auto conn = pool->connection();
         TEST_ASSERT( events == std::vector< std::string >{ "discard", "create", "created", "borrow" } );
         events.clear();
         conn->reset_log_handler();
      }
      TEST_ASSERT( events == std::vector< std::string >{ "release", "discard" } );
      TEST_ASSERT( pool->empty() );
      pool->valid = true;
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

   // LCOV_EXCL_START
   auto my_poll( const int /*unused*/, const bool /*unused*/, const int /*unused*/ ) -> tao::pq::poll::status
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

         auto operator()( int, bool, int ) const -> tao::pq::poll::status
         {
            return tao::pq::poll::status::again;
         }

         void operator()( const tao::pq::notification& ) const {}
      };

      // Checkout intentionally copies the pool default, so borrow before installing it.
      const auto conn = pool->connection();
      using poll_ref = const std::function< tao::pq::poll::callback >&;
      using notification_ref = const std::function< void( const tao::pq::notification& ) >&;
      static_assert( std::is_same_v< decltype( pool->poll_callback() ), poll_ref > );
      static_assert( std::is_same_v< decltype( conn->poll_callback() ), poll_ref > );
      static_assert( std::is_same_v< decltype( conn->notification_handler() ), notification_ref > );

      pool->set_poll_callback( throwing_copy{} );
      conn->set_poll_callback( throwing_copy{} );
      conn->set_notification_handler( throwing_copy{} );
      TEST_ASSERT( pool->poll_callback().target< throwing_copy >() );
      TEST_ASSERT( conn->poll_callback().target< throwing_copy >() );
      TEST_ASSERT( conn->notification_handler().target< throwing_copy >() );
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
            conn->listen( "taopq_pool", [ count ]( const char* ) { ++*count; } );
            conn->set_notification_handler( "another_channel", [ count ]( const char* ) { ++*count; } );
            conn->notify( "taopq_pool" );
            TEST_ASSERT( *count == 2 );
            conn->set_poll_callback( [ count, poll = conn->poll_callback() ]( int socket, bool write, int timeout ) {
               ++*count;
               return poll( socket, write, timeout );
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
      TEST_ASSERT( pool->size() == 1 );
      TEST_ASSERT( captures.expired() );
      TEST_ASSERT( logger.expired() );

      int received = 0;
      const auto conn = pool->connection();
      TEST_ASSERT( conn->execute( "SELECT pg_backend_pid()" ).as< int >() == backend );
      TEST_ASSERT( !conn->notification_handler() );
      TEST_ASSERT( !conn->notification_handler( "taopq_pool" ) );
      TEST_ASSERT( !conn->notification_handler( "another_channel" ) );
      TEST_ASSERT( !conn->log_handler() );
      conn->set_notification_handler( "taopq_pool", [ &received ]( const char* ) { ++received; } );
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
      TEST_ASSERT( first && owner.log_handler() == first );
      first.reset();
      auto snapshot = owner.log_handler();

      auto second = std::make_shared< const tao::pq::log >();
      const std::weak_ptr< const tao::pq::log > replacement = second;
      owner.set_log_handler( std::move( second ) );
      TEST_ASSERT( !second );
      TEST_ASSERT( !replacement.expired() && owner.log_handler() == replacement.lock() );
      owner.reset_log_handler();
      TEST_ASSERT( !owner.log_handler() && replacement.expired() );
      TEST_ASSERT( snapshot && snapshot == original.lock() );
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
      TEST_ASSERT( pool->size() == 1 );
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
         TEST_ASSERT( pool->attached() == 1 );
         TEST_ASSERT( pool->empty() );
         TEST_ASSERT( copy->execute( "SELECT 42" ).as< int >() == 42 );
      }
      TEST_ASSERT( borrowing.expired() );
      TEST_ASSERT( pool->attached() == 0 );
      TEST_ASSERT( pool->size() == 1 );

      const auto tr = pool->connection()->transaction();
      TEST_ASSERT( borrowing.expired() );
      TEST_ASSERT( pool->attached() == 1 );
      TEST_ASSERT( pool->empty() );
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
      TEST_ASSERT( pool->size() == 1 );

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
      TEST_ASSERT( pool->empty() );
      TEST_ASSERT( pool->attached() == 0 );
      {
         const auto conn = pool->connection();
         conn->execute( "BEGIN" );
         TEST_THROWS( conn->execute( "SELECT 1 / 0" ) );
         TEST_ASSERT( conn->transaction_status() == tao::pq::transaction_status::error );
      }
      TEST_ASSERT( pool->empty() );
      TEST_ASSERT( pool->attached() == 0 );
      TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( pool->size() == 1 );
   }

   void check_attachment( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      {
         const auto c = pool->connection();
         tao::pq::connection_pool::detach( c );
         TEST_ASSERT( pool->attached() == 0 );
         tao::pq::connection_pool::attach( c, pool );
         TEST_ASSERT( pool->attached() == 1 );
      }
      TEST_ASSERT( pool->attached() == 0 );
      TEST_ASSERT( pool->size() == 1 );
      {
         const auto c = pool->connection();
         TEST_ASSERT( pool->attached() == 1 );
         tao::pq::connection_pool::detach( c );
      }
      TEST_ASSERT( pool->attached() == 0 );
      TEST_ASSERT( pool->empty() );
   }

   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );

      check_lifecycle( tao::pq::connection_pool::create< test_connection_pool >( connection_string ) );
      check_callback_getters( tao::pq::connection_pool::create( connection_string ) );
      check_pool_logger( tao::pq::connection_pool::create( connection_string ) );
      check_ownership( connection_string );
      check_session_reuse( tao::pq::connection_pool::create( connection_string ) );
      check_transaction_discard( tao::pq::connection_pool::create( connection_string ) );
      check_attachment( tao::pq::connection_pool::create( connection_string ) );

      const auto pool = tao::pq::connection_pool::create< limited_connection_pool >( connection_string );

      TEST_ASSERT( pool->empty() );
      TEST_ASSERT( pool->attached() == 0 );

      check_callback_ownership( pool );
      TEST_ASSERT( pool->connection() );

      TEST_ASSERT( !pool->empty() );
      TEST_ASSERT( pool->size() == 1 );
      TEST_ASSERT( pool->attached() == 0 );

      TEST_ASSERT( pool->connection()->execute( "SELECT 1" ).as< int >() == 1 );

      TEST_ASSERT( pool->size() == 1 );
      TEST_ASSERT( pool->attached() == 0 );

      {
         const auto conn = pool->connection();
         TEST_ASSERT( pool->connection() );
         TEST_ASSERT( conn->execute( "SELECT 2" ).as< int >() == 2 );

         TEST_ASSERT( pool->size() == 1 );
         TEST_ASSERT( pool->attached() == 1 );

         const auto pool2 = tao::pq::connection_pool::create( connection_string );
         TEST_ASSERT( pool->connection()->execute( "SELECT 3" ).as< int >() == 3 );
         TEST_ASSERT( pool2->connection()->execute( "SELECT 4" ).as< int >() == 4 );
         TEST_ASSERT( conn->execute( "SELECT 5" ).as< int >() == 5 );
         TEST_ASSERT( pool2->connection()->execute( "SELECT 6" ).as< int >() == 6 );
      }

      TEST_ASSERT( pool->size() == 2 );
      TEST_ASSERT( pool->attached() == 0 );
      {
         [[maybe_unused]] const auto c0 = pool->connection();
         [[maybe_unused]] const auto c1 = pool->connection();
         TEST_ASSERT( pool->empty() );
         TEST_ASSERT( pool->attached() == 2 );
         {
            [[maybe_unused]] const auto c2 = pool->connection();
            [[maybe_unused]] const auto c3 = pool->connection();
            TEST_ASSERT( pool->empty() );
            TEST_ASSERT( pool->attached() == 4 );

            TEST_THROWS( pool->connection() );

            TEST_ASSERT( pool->empty() );
            TEST_ASSERT( pool->attached() == 4 );
         }
         TEST_ASSERT( pool->size() == 2 );
         TEST_ASSERT( pool->attached() == 2 );
      }
      TEST_ASSERT( pool->size() == 4 );
      TEST_ASSERT( pool->attached() == 0 );

      {
         using callback_t = tao::pq::poll::status ( * )( int, bool, int );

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
