// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifdef _WIN32
#include <winsock2.h>
#else
#include <unistd.h>
#endif

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <concepts>
#include <cstddef>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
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

   void check_self_removal( tao::pq::connection& c )
   {
      c.listen( "taopq_once" );
      std::weak_ptr< int > global;
      std::weak_ptr< int > channel;
      const auto capture = []( std::weak_ptr< int >& observer ) {
         auto state = std::make_shared< int >( 42 );
         observer = state;
         return state;
      };
      c.set_notification_handler( [ &, state = capture( global ) ]( const auto& ) {
         c.reset_notification_handler();
         TEST_ASSERT( !c.notification_handler() );
         TEST_ASSERT( !global.expired() );
         TEST_ASSERT( *state == 42 );
      } );
      c.set_notification_handler( "taopq_once", [ &, state = capture( channel ) ]( const char* ) {
         c.reset_notification_handler( "taopq_once" );
         TEST_ASSERT( !c.notification_handler( "taopq_once" ) );
         TEST_ASSERT( !channel.expired() );
         throw *state;
      } );
      c.notify( "taopq_once" );
      TEST_ASSERT( global.expired() );
      TEST_ASSERT( channel.expired() );
      const auto failure = c.take_notification_exception();
      TEST_ASSERT( failure );
      try {
         std::rethrow_exception( failure );
      }
      catch( int value ) {
         TEST_ASSERT( value == 42 );
      }
      c.unlisten( "taopq_once" );
   }

   void check_handler_snapshots( tao::pq::connection& c )
   {
      c.listen( "taopq_snapshot" );
      std::vector< std::string > events;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.notification = [ & ]( const auto&, const auto& n ) {
         events.emplace_back( n.payload() );
         if( events.size() == 1 ) {
            c.set_notification_handler( [ & ]( const auto& ) {
               events.emplace_back( "second global" );
               c.reset_notification_handler( "taopq_snapshot" );
            } );
         }
      };
      c.set_log_handler( logger );
      c.set_notification_handler( [ & ]( const auto& ) {
         events.emplace_back( "first global" );
         c.set_notification_handler( "taopq_snapshot", [ & ]( const char* ) {
            events.emplace_back( "second channel" );
            c.reset_notification_handler();
         } );
      } );
      c.set_notification_handler( "taopq_snapshot", [ & ]( const char* ) { events.emplace_back( "first channel" ); } );
      const auto tr = c.transaction();
      tr->execute( "NOTIFY taopq_snapshot, 'one'" );
      tr->execute( "NOTIFY taopq_snapshot, 'two'" );
      tr->execute( "NOTIFY taopq_snapshot, 'three'" );
      tr->commit();
      c.reset_log_handler();
      TEST_ASSERT( events == std::vector< std::string >{ "one", "first global", "first channel", "two", "second global", "second channel", "three" } );
      TEST_ASSERT( !c.take_notification_exception() );
      c.unlisten( "taopq_snapshot" );
   }

   void check_self_replacement( tao::pq::connection& c )
   {
      c.listen( "taopq_replace" );
      std::vector< std::string > events;
      c.set_notification_handler( [ & ]( const auto& ) {
         c.set_notification_handler( [ & ]( const auto& ) { events.emplace_back( "new global" ); } );
         c.set_notification_handler( "taopq_replace", [ & ]( const char* ) {
            c.set_notification_handler( "taopq_replace", [ & ]( const char* ) { events.emplace_back( "new channel" ); } );
            events.emplace_back( "old channel" );
         } );
         events.emplace_back( "old global" );
      } );
      c.notify( "taopq_replace" );
      c.notify( "taopq_replace" );
      c.notify( "taopq_replace" );
      TEST_ASSERT( events == std::vector< std::string >{ "old global", "new global", "old channel", "new global", "new channel" } );
      TEST_ASSERT( !c.take_notification_exception() );
      c.reset_notification_handler();
      c.reset_notification_handler( "taopq_replace" );
      c.unlisten( "taopq_replace" );
   }

   struct copy_failure
   {};

   struct counting_handler
   {
      bool& reject_copy;
      std::vector< int >& calls;
      int count = 0;

      counting_handler( bool& reject, std::vector< int >& result ) noexcept
         : reject_copy( reject ),
           calls( result )
      {}

      counting_handler( const counting_handler& other )
         : counting_handler( other.reject_copy, other.calls )
      {
         if( reject_copy ) {
            throw copy_failure{};
         }
         count = other.count;
      }

      counting_handler( counting_handler&& ) noexcept = default;
      ~counting_handler() = default;
      void operator=( const counting_handler& ) = delete;
      void operator=( counting_handler&& ) = delete;

      void operator()( const auto& )
      {
         calls.push_back( ++count );
      }
   };

   void check_handler_getters( const std::string& info )
   {
      using global_handler = std::function< void( const tao::pq::notification& ) >;
      using channel_handler = std::function< void( const char* ) >;
      constexpr std::string_view name = "taopq_getters";
      bool reject_copy = true;
      std::vector< int > calls;
      auto connection = tao::pq::connection::create( info );
      const auto& c = *connection;
      static_assert( std::same_as< decltype( c.notification_handler() ), std::shared_ptr< const global_handler > > );
      static_assert( std::same_as< decltype( c.notification_handler( name ) ), std::shared_ptr< const channel_handler > > );
      static_assert( noexcept( c.notification_handler() ) );
      static_assert( noexcept( c.notification_handler( name ) ) );
      TEST_ASSERT( !c.notification_handler() );
      TEST_ASSERT( !c.notification_handler( name ) );

      global_handler first = counting_handler( reject_copy, calls );
      channel_handler second = counting_handler( reject_copy, calls );
      connection->set_notification_handler( std::move( first ) );
      connection->listen( name, std::move( second ) );
      const auto global = c.notification_handler();
      const auto channel = c.notification_handler( name );
      TEST_ASSERT( global && channel );
      TEST_ASSERT( global == c.notification_handler() );
      TEST_ASSERT( channel == c.notification_handler( name ) );
      ( *channel )( "manual" );
      connection->notify( name, "automatic" );
      TEST_ASSERT( calls == std::vector< int >{ 1, 1, 2 } );

      connection->reset_notification_handler();
      connection->set_notification_handler( name, counting_handler( reject_copy, calls ) );
      TEST_ASSERT( !c.notification_handler() );
      const auto replacement = c.notification_handler( name );
      TEST_ASSERT( replacement && replacement != channel );
      const std::weak_ptr< tao::pq::connection > lifetime = connection;
      connection.reset();
      TEST_ASSERT( lifetime.expired() );
      const auto* target = global->target< counting_handler >();
      TEST_ASSERT( target && target->count == 1 );
      ( *channel )( "after destruction" );
      ( *replacement )( "after destruction" );
      TEST_ASSERT( calls == std::vector< int >{ 1, 1, 2, 3, 1 } );
   }

   void check_registration( tao::pq::connection& c )
   {
      static_assert( noexcept( c.reset_notification_handler() ) );
      static_assert( noexcept( c.reset_notification_handler( std::string_view{} ) ) );
      static_assert( !noexcept( c.set_notification_handler( {} ) ) );
      c.listen( "taopq_count" );
      c.listen( "taopq_missing" );
      bool reject_copy = false;
      std::vector< int > calls;
      const std::function< void( const char* ) > channel = counting_handler( reject_copy, calls );
      const std::function< void( const tao::pq::notification& ) > global = counting_handler( reject_copy, calls );
      c.set_notification_handler( global );
      c.set_notification_handler( "taopq_count", channel );
      reject_copy = true;
      const auto expect_failure = []( const auto& operation ) {
         try {
            operation();
            TEST_FAILED;
         }
         catch( const copy_failure& ) {
            return;
         }
      };
      expect_failure( [ & ] { c.set_notification_handler( global ); } );
      expect_failure( [ & ] { c.set_notification_handler( "taopq_count", channel ); } );
      expect_failure( [ & ] { c.set_notification_handler( "taopq_missing", channel ); } );
      c.notify( "taopq_count" );
      c.notify( "taopq_count" );
      TEST_ASSERT( calls == std::vector< int >{ 1, 1, 2, 2 } );

      c.set_notification_handler( {} );
      c.set_notification_handler( "taopq_count", {} );
      TEST_ASSERT( !c.notification_handler() );
      TEST_ASSERT( !c.notification_handler( "taopq_count" ) );
      // Neither a failed insertion nor an empty registration may leave an empty callable in the map.
      c.notify( "taopq_missing" );
      c.notify( "taopq_count" );
      TEST_ASSERT( calls.size() == 4 );
      TEST_ASSERT( !c.take_notification_exception() );
      c.unlisten( "taopq_count" );
      c.unlisten( "taopq_missing" );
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

   void check_recursive_delivery( tao::pq::connection& c, tao::pq::connection& sender )
   {
      c.listen( "taopq_recursive" );
      int reads = 0;
      int logged = 0;
      int delivered = 0;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.consume_input.before = [ & ]( const auto& ) { ++reads; };
      log->connection.notification = [ & ]( const auto&, const auto& ) {
         const auto before = reads;
         try {
            c.get_notifications();
            TEST_FAILED;
         }
         catch( const std::logic_error& ) {
            TEST_ASSERT( reads == before );
            ++logged;
         }
      };
      c.set_log_handler( log );
      c.set_notification_handler( [ & ]( const auto& ) {
         sender.handle_notifications();
         c.handle_notifications();
      } );
      c.set_notification_handler( "taopq_recursive", [ & ]( const char* ) { ++delivered; } );
      c.notify( "taopq_recursive" );
      TEST_ASSERT( logged == 1 && delivered == 1 );
      const auto failure = c.take_notification_exception();
      TEST_ASSERT( failure );
      try {
         std::rethrow_exception( failure );
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         TEST_ASSERT( !c.take_notification_exception() );
      }

      sender.notify( "taopq_recursive" );
      const auto end = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
      try {
         do {
            c.get_notifications();
         } while( std::chrono::steady_clock::now() < end );
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         TEST_ASSERT( logged == 2 && delivered == 1 );
      }
      TEST_ASSERT( !c.take_notification_exception() );
      c.reset_notification_handler();
      c.get_notifications();
      c.notify( "taopq_recursive" );
      TEST_ASSERT( logged == 3 && delivered == 2 );
      c.reset_log_handler();
      c.reset_notification_handler( "taopq_recursive" );
      c.unlisten( "taopq_recursive" );
   }

   void check_delivery_lifetime( const std::string& info, tao::pq::connection& sender )
   {
      const auto check = [ & ]( auto deliver ) {
         auto c = tao::pq::connection::create( info );
         const std::weak_ptr< tao::pq::connection > lifetime = c;
         bool delivered = false;
         c->set_notification_handler( [ & ]( const auto& ) {
            c.reset();
            TEST_ASSERT( !lifetime.expired() );
         } );
         c->listen( "taopq_lifetime", [ & ]( const char* ) {
            TEST_ASSERT( !c && !lifetime.expired() );
            delivered = true;
         } );
         sender.notify( "taopq_lifetime" );
         const auto end = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
         do {
            deliver( *c );
         } while( c && std::chrono::steady_clock::now() < end );
         TEST_ASSERT( delivered && lifetime.expired() );
      };
      check( []( auto& c ) { c.get_notifications(); } );
      check( []( auto& c ) {
         c.consume_input();
         c.handle_notifications();
      } );
      check( [ id = 0 ]( auto& c ) mutable { c.prepare( "lookup" + std::to_string( ++id ), "SELECT 1" ); } );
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
      check_handler_getters( connection_string );
      const auto connection = tao::pq::connection::create( connection_string );
      check_delivery_lifetime( connection_string, *connection );
      check_recursive_delivery( *tao::pq::connection::create( connection_string ), *connection );
      check_notification_logging( connection );
      check_self_removal( *connection );
      check_handler_snapshots( *connection );
      check_self_replacement( *connection );
      check_registration( *connection );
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

#ifdef _WIN32
      closesocket( connection->socket() );
#else
      close( connection->socket() );
#endif

      TEST_THROWS( connection->get_notifications() );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
