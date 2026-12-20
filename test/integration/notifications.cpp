// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#if defined( _WIN32 )
#include <winsock2.h>
#else
#include <unistd.h>
#endif

#include "utils/getenv.hpp"
#include "utils/macros.hpp"

#include <chrono>
#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   std::size_t counter = 0;

   void handle_notification( const tao::pq::notification& n )
   {
      std::cout << "channel '" << n.channel() << "' received '" << n.payload() << "'\n";
      ++counter;
   }

   std::size_t foo_counter = 0;

   void handle_foo_notification( const char* payload )
   {
      std::cout << "foo handler received '" << payload << "'\n";
      ++foo_counter;
   }

   void check_notification_logging( const std::shared_ptr< tao::pq::connection >& connection )
   {
      std::vector< std::string > events;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.notification = [ & ]( const tao::pq::connection& c, const tao::pq::notification& n ) {
         TEST_ASSERT( &c == connection.get() );
         TEST_ASSERT( std::string_view( n.channel() ) == "taopq_log" );
         events.emplace_back( n.payload() );
         throw std::runtime_error( "logging failed" );
      };
      connection->set_log_handler( log );
      connection->listen( "taopq_log" );
      connection->notify( "taopq_log", "no handlers" );
      connection->get_notifications();
      TEST_ASSERT( events == std::vector< std::string >{ "no handlers" } );

      events.clear();
      connection->set_notification_handler( [ & ]( const auto& ) { events.emplace_back( "global" ); } );
      connection->set_notification_handler( "taopq_log", [ & ]( const char* ) { events.emplace_back( "channel" ); } );
      connection->notify( "taopq_log", "logged" );
      TEST_ASSERT( events == std::vector< std::string >{ "logged", "global", "channel" } );

      events.clear();
      connection->unlisten( "taopq_log" );
      connection->notify( "taopq_log", "not subscribed" );
      TEST_ASSERT( events.empty() );
      connection->reset_log_handler();
      connection->listen( "taopq_log" );
      connection->notify( "taopq_log", "logging disabled" );
      TEST_ASSERT( events == std::vector< std::string >{ "global", "channel" } );
      connection->unlisten( "taopq_log" );
      connection->reset_notification_handler( "taopq_log" );
      connection->reset_notification_handler();
   }

   void check_commit_notifications( const std::shared_ptr< tao::pq::connection >& connection )
   {
      connection->execute( "CREATE TEMP TABLE notification_commit (id INTEGER PRIMARY KEY)" );
      connection->listen( "taopq_commit" );
      std::vector< std::string > events;
      connection->set_notification_handler( [ & ]( const auto& n ) {
         events.emplace_back( n.payload() );
         throw std::runtime_error( n.payload() );
      } );
      connection->set_notification_handler( "taopq_commit", [ & ]( const char* payload ) {
         events.emplace_back( payload );
         throw 42;
      } );
      const auto tr = connection->transaction();
      tr->execute( "INSERT INTO notification_commit VALUES (1)" );
      tr->execute( "NOTIFY taopq_commit, 'first'" );
      tr->execute( "NOTIFY taopq_commit, 'second'" );
      tr->commit();
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT id FROM notification_commit" ).as< int >() == 1 );
      TEST_ASSERT( events == std::vector< std::string >{ "first", "first", "second", "second" } );
      const auto failure = connection->take_notification_exception();
      TEST_ASSERT( failure );
      try {
         std::rethrow_exception( failure );
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "first" );
      }
      TEST_ASSERT( !connection->take_notification_exception() );
      connection->reset_notification_handler();
      auto child = connection->direct()->subtransaction();
      child->execute( "NOTIFY taopq_commit, 'channel'" );
      child->commit();
      child.reset();
      TEST_ASSERT( connection->is_idle() );
      const auto channel_failure = connection->take_notification_exception();
      TEST_ASSERT( channel_failure );
      try {
         std::rethrow_exception( channel_failure );
      }
      catch( int error ) {
         TEST_ASSERT( error == 42 );
      }
      connection->reset_notification_handler( "taopq_commit" );
      connection->unlisten( "taopq_commit" );
   }

   void check_notification_delivery( const std::shared_ptr< tao::pq::connection_pool >& pool, const std::shared_ptr< tao::pq::connection >& sender )
   {
      {
         const auto c = pool->connection();
         c->listen( "taopq_delivery", []( const char* ) { throw 42; } );
         sender->notify( "taopq_delivery" );
         const auto end = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
         try {
            do {
               c->get_notifications();
            } while( std::chrono::steady_clock::now() < end );
            TEST_FAILED;
         }
         catch( int error ) {
            TEST_ASSERT( error == 42 );
         }
         TEST_ASSERT( !c->take_notification_exception() );
         c->notify( "taopq_delivery" );
         TEST_ASSERT( c->is_idle() );
         c->unlisten( "taopq_delivery" );
      }
      TEST_ASSERT( pool->size() == 1 );
      TEST_ASSERT( !pool->connection()->take_notification_exception() );
   }

   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      const auto connection = tao::pq::connection::create( connection_string );
      check_notification_logging( connection );
      check_commit_notifications( connection );
      check_notification_delivery( tao::pq::connection_pool::create( connection_string ), connection );

      TEST_EXECUTE( connection->set_notification_handler( handle_notification ) );
      TEST_EXECUTE( connection->listen( "FOO", handle_foo_notification ) );
      TEST_ASSERT( counter == 0 );
      TEST_ASSERT( foo_counter == 0 );

      TEST_EXECUTE( connection->notify( "FOO" ) );
      TEST_ASSERT( counter == 1 );
      TEST_ASSERT( foo_counter == 1 );

      TEST_ASSERT( connection->notification_handler( "FOO" ) );
      TEST_ASSERT( !connection->notification_handler( "BAR" ) );
      TEST_EXECUTE( connection->reset_notification_handler( "FOO" ) );
      TEST_ASSERT( !connection->notification_handler( "FOO" ) );

      TEST_EXECUTE( connection->notify( "FOO", "with payload" ) );
      TEST_ASSERT( counter == 2 );
      TEST_ASSERT( foo_counter == 1 );

      TEST_EXECUTE( connection->unlisten( "FOO" ) );
      TEST_EXECUTE( connection->notify( "FOO" ) );
      TEST_EXECUTE( connection->get_notifications() );
      TEST_ASSERT( counter == 2 );

      TEST_ASSERT( connection->notification_handler() );
      TEST_EXECUTE( connection->reset_notification_handler() );
      TEST_ASSERT( !connection->notification_handler() );

#if defined( _WIN32 )
      closesocket( connection->socket() );
#else
      close( connection->socket() );
#endif

      TEST_THROWS( connection->get_notifications() );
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
