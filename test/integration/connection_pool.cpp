// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <tao/pq.hpp>
#include <tao/pq/internal/unreachable.hpp>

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

   // LCOV_EXCL_START
   auto my_poll( const int /*unused*/, const bool /*unused*/, const int /*unused*/ ) -> tao::pq::poll::status
   {
      TAO_PQ_INTERNAL_UNREACHABLE;
   }
   // LCOV_EXCL_STOP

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

   void check_pool_logger( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      TEST_ASSERT( !pool->log_handler() );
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

   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );

      check_pool_logger( tao::pq::connection_pool::create( connection_string ) );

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

auto main() -> int  // NOLINT(bugprone-exception-escape)
{
   try {
      run();
   }
   // LCOV_EXCL_START
   catch( const std::exception& e ) {
      std::cerr << "exception: " << e.what() << '\n';
      throw;
   }
   catch( ... ) {
      std::cerr << "unknown exception\n";
      throw;
   }
   // LCOV_EXCL_STOP
}
