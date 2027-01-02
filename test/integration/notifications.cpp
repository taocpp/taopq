// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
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

#include <libpq-fe.h>

#include <tao/pq.hpp>
#include <tao/pq/internal/config.hpp>

namespace
{
   using clock_type = std::chrono::steady_clock;

   [[nodiscard]] auto input_deadline() -> clock_type::time_point
   {
      return clock_type::now() + std::chrono::seconds( 5 );
   }

   void wait_for_input( const tao::pq::connection& c, const clock_type::time_point end = input_deadline() )
   {
      while( true ) {
         const auto remaining = std::chrono::ceil< std::chrono::milliseconds >( end - clock_type::now() );
         if( remaining.count() <= 0 ) {
            throw std::runtime_error( "timed out waiting for notification input" );
         }
         const auto status = c.poll_callback()( { .socket = c.socket(), .read = true, .write = false }, remaining );
         if( status == tao::pq::poll::status::readable ) {
            return;
         }
         if( status != tao::pq::poll::status::again ) {
            throw std::runtime_error( "notification socket did not become readable" );
         }
      }
   }

   void receive_until( tao::pq::connection& c, const auto& done )
   {
      const auto end = input_deadline();
      while( true ) {
         c.read_and_dispatch_notifications();
         if( done() ) {
            return;
         }
         wait_for_input( c, end );
      }
   }

   std::size_t counter = 0;

   void handle_notification( const tao::pq::notification& n )
   {
      std::cout << "channel '" << n.channel() << "' received '" << n.payload() << "'\n";
      ++counter;
   }

   std::size_t foo_counter = 0;

   void handle_foo_notification( const tao::pq::notification& n )
   {
      std::cout << "foo handler received '" << n.payload() << "'\n";
      ++foo_counter;
   }

   void check_channel_delivery( tao::pq::connection& listener, tao::pq::connection& sender )
   {
      static_assert( std::same_as< decltype( std::declval< tao::pq::notification& >().underlying_raw_ptr() ), const PGnotify* > );
      using message = std::pair< std::string, std::string >;
      const std::vector< message > messages = {
         { "select", "lower" },
         { "SELECT", std::string( 64, 'x' ) },
         { "Mixed \"case\"; --", "it's $1 \\ \"quoted\"" },
         { std::string( 61, 'x' ) + "\xc3\xa9", "caf\xc3\xa9" },
         { "*", "" }
      };
      std::vector< message > global;
      std::vector< message > routed;
      listener.set_notification_handler( [ & ]( const tao::pq::notification& n ) {
         global.emplace_back( n.channel(), n.payload() );
      } );
      for( const auto& [ channel, payload ] : messages ) {
         listener.set_notification_handler( channel, [ &routed, name = channel, pid = sender.backend_pid() ]( const tao::pq::notification& n ) {
            TEST_ASSERT( n.channel() == name );
            TEST_ASSERT( n.underlying_raw_ptr()->be_pid == pid );
            routed.emplace_back( n.channel(), n.payload() );
         } );
         listener.listen( channel );
      }

      for( const auto& [ channel, payload ] : messages ) {
         sender.notify( channel, payload );
      }
      receive_until( listener, [ & ] { return global.size() >= messages.size(); } );
      TEST_ASSERT( global == messages );
      TEST_ASSERT( routed == messages );

      // A later message on a different channel confirms delivery has caught up.
      global.clear();
      routed.clear();
      for( const auto& [ channel, payload ] : messages ) {
         if( channel != "select" ) {
            listener.unlisten( channel );
            sender.notify( channel );
         }
      }
      sender.notify( "select", "still listening" );
      receive_until( listener, [ & ] { return !global.empty(); } );
      TEST_ASSERT( global == std::vector< message >{ { "select", "still listening" } } );
      TEST_ASSERT( routed == global );

      listener.unlisten( "select" );
      listener.reset_notification_handler();
      for( const auto& [ channel, payload ] : messages ) {
         listener.reset_notification_handler( channel );
      }
   }

   void check_notify_parameters( tao::pq::connection& c )
   {
      constexpr std::string_view channel = "taopq \"Mixed\" 'channel'";
      std::vector< std::string > received;
      c.set_notification_handler( channel, [ & ]( const auto& n ) { received.emplace_back( n.payload() ); } );
      c.listen( channel );

      int queries = 0;
      const auto log = std::make_shared< tao::pq::log >();
      constexpr auto payload = std::string_view( "it's $1!" ).substr( 0, 7 );
      log->connection.send_query.before = [ & ]( const auto&, const std::string_view sql, const int count, const Oid* types, const auto* values, const int* lengths, const int* formats ) {
         TEST_ASSERT( sql == "SELECT pg_catalog.pg_notify( $1, $2 )" );
         TEST_ASSERT( count == 2 );
         TEST_ASSERT( ( types[ 0 ] == 0 ) && ( types[ 1 ] == 0 ) );
         TEST_ASSERT( values[ 0 ] && values[ 1 ] );
         const auto expected = ( queries == 2 ) ? payload : std::string_view{};
         if constexpr( TAOPQ_USE_EXPLICIT_TEXT_LENGTHS ) {
            TEST_ASSERT( ( formats[ 0 ] == 0x10000 ) && ( formats[ 1 ] == 0x10000 ) );
            TEST_ASSERT( lengths[ 0 ] == static_cast< int >( channel.size() ) );
            TEST_ASSERT( lengths[ 1 ] == static_cast< int >( expected.size() ) );
         }
         else {
            TEST_ASSERT( ( formats[ 0 ] == 0 ) && ( formats[ 1 ] == 0 ) );
            TEST_ASSERT( ( lengths[ 0 ] == 0 ) && ( lengths[ 1 ] == 0 ) );
            TEST_ASSERT( ( values[ 0 ] == channel ) && ( values[ 1 ] == expected ) );
         }
         ++queries;
      };
      c.set_log_handler( log );
      c.notify( channel );
      c.notify( channel, "" );
      c.notify( channel, payload );
      c.reset_log_handler();
      TEST_ASSERT( queries == 3 );
      TEST_ASSERT( received == std::vector< std::string >{ "", "", "it's $1" } );

      // Exercise server-side rejection without assuming the default payload limit.
      try {
         c.notify( channel, std::string( 65536, 'x' ) );
         TEST_FAILED;
      }
      catch( const tao::pq::invalid_parameter_value& e ) {
         TEST_ASSERT( e.sqlstate == "22023" );
      }

      c.unlisten( channel );
      c.reset_notification_handler( channel );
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
      connection->read_and_dispatch_notifications();
      TEST_ASSERT( events == std::vector< std::string >{ "no handlers" } );

      events.clear();
      connection->set_notification_handler( [ & ]( const auto& ) { events.emplace_back( "global" ); } );
      connection->set_notification_handler( "taopq_log", [ & ]( const auto& ) { events.emplace_back( "channel" ); } );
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
      c.set_notification_handler( "taopq_once", [ &, state = capture( channel ) ]( const auto& ) {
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
         c.set_notification_handler( "taopq_snapshot", [ & ]( const auto& ) {
            events.emplace_back( "second channel" );
            c.reset_notification_handler();
         } );
      } );
      c.set_notification_handler( "taopq_snapshot", [ & ]( const auto& ) { events.emplace_back( "first channel" ); } );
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
      c.set_notification_handler( [ & ]( const tao::pq::notification& ) {
         c.set_notification_handler( [ & ]( const tao::pq::notification& ) { events.emplace_back( "new global" ); } );
         c.set_notification_handler( "taopq_replace", [ & ]( const tao::pq::notification& ) {
            c.set_notification_handler( "taopq_replace", [ & ]( const tao::pq::notification& ) { events.emplace_back( "new channel" ); } );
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

      void operator()( const tao::pq::notification& )
      {
         calls.push_back( ++count );
      }
   };

   void check_handler_getters( const std::string& info )
   {
      using callback = std::function< void( const tao::pq::notification& ) >;
      constexpr std::string_view name = "taopq_getters";
      bool reject_copy = true;
      std::vector< int > calls;
      auto connection = tao::pq::connection::create( info );
      const auto& c = *connection;
      static_assert( std::same_as< decltype( c.notification_handler() ), std::shared_ptr< const callback > > );
      static_assert( std::same_as< decltype( c.notification_handler( name ) ), std::shared_ptr< const callback > > );
      static_assert( noexcept( c.notification_handler() ) );
      static_assert( noexcept( c.notification_handler( name ) ) );
      TEST_ASSERT( !c.notification_handler() );
      TEST_ASSERT( !c.notification_handler( name ) );

      callback first = counting_handler( reject_copy, calls );
      callback second = counting_handler( reject_copy, calls );
      connection->set_notification_handler( std::move( first ) );
      connection->set_notification_handler( name, std::move( second ) );
      connection->listen( name );
      const auto global = c.notification_handler();
      const auto channel = c.notification_handler( name );
      TEST_ASSERT( global && channel );
      TEST_ASSERT( global == c.notification_handler() );
      TEST_ASSERT( channel == c.notification_handler( name ) );
      connection->notify( name, "automatic" );
      TEST_ASSERT( calls == std::vector< int >{ 1, 1 } );

      connection->reset_notification_handler();
      connection->set_notification_handler( name, counting_handler( reject_copy, calls ) );
      TEST_ASSERT( !c.notification_handler() );
      const auto replacement = c.notification_handler( name );
      TEST_ASSERT( replacement && ( replacement != channel ) );
      const std::weak_ptr< tao::pq::connection > lifetime = connection;
      connection.reset();
      TEST_ASSERT( lifetime.expired() );
      const auto* target = global->target< counting_handler >();
      TEST_ASSERT( target && ( target->count == 1 ) );
      const auto other = tao::pq::connection::create( info );
      static_assert( noexcept( other->set_notification_handler( global ) ) );
      other->set_notification_handler( global );
      other->set_notification_handler( name, channel );
      TEST_ASSERT( other->notification_handler() == global );
      TEST_ASSERT( other->notification_handler( name ) == channel );
      other->listen( name );
      other->notify( name );
      TEST_ASSERT( calls == std::vector< int >{ 1, 1, 2, 2 } );

      const auto missing = other->notification_handler( "missing" );
      other->set_notification_handler( missing );
      other->set_notification_handler( name, replacement );
      other->notify( name );
      TEST_ASSERT( calls == std::vector< int >{ 1, 1, 2, 2, 1 } );
      other->set_notification_handler( name, missing );
      TEST_ASSERT( !other->notification_handler( name ) );

      const auto empty = std::make_shared< const callback >();
      other->set_notification_handler( empty );
      other->set_notification_handler( name, empty );
      TEST_ASSERT( !other->notification_handler() && !other->notification_handler( name ) );
   }

   void check_registration( tao::pq::connection& c )
   {
      static_assert( noexcept( c.reset_notification_handler() ) );
      static_assert( noexcept( c.reset_notification_handler( std::string_view{} ) ) );
      c.listen( "taopq_count" );
      c.listen( "taopq_missing" );
      bool reject_copy = false;
      std::vector< int > calls;
      const counting_handler handler( reject_copy, calls );
      const std::function< void( const tao::pq::notification& ) > callback = handler;
      c.set_notification_handler( callback );
      c.set_notification_handler( "taopq_count", callback );
      // All registered copies share this flag. Address it through the handler so Clang sees the alias.
      handler.reject_copy = true;
      const auto expect_failure = []( const auto& operation ) {
         try {
            operation();
            TEST_FAILED;
         }
         catch( const copy_failure& ) {
            return;
         }
      };
      expect_failure( [ & ] { c.set_notification_handler( callback ); } );
      expect_failure( [ & ] { c.set_notification_handler( "taopq_count", callback ); } );
      expect_failure( [ & ] { c.set_notification_handler( "taopq_missing", callback ); } );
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
      connection->set_notification_handler( "taopq_commit", [ & ]( const auto& n ) {
         events.emplace_back( n.payload() );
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
            c.read_and_dispatch_notifications();
            TEST_FAILED;
         }
         catch( const std::logic_error& ) {
            TEST_ASSERT( reads == before );
            ++logged;
         }
      };
      c.set_log_handler( log );
      c.dispatch_notifications();
      TEST_ASSERT( reads == 0 );
      c.read_and_dispatch_notifications();
      TEST_ASSERT( reads == 1 );
      c.set_notification_handler( [ & ]( const auto& ) {
         sender.dispatch_notifications();
         c.dispatch_notifications();
      } );
      c.set_notification_handler( "taopq_recursive", [ & ]( const auto& ) { ++delivered; } );
      c.notify( "taopq_recursive" );
      TEST_ASSERT( ( logged == 1 ) && ( delivered == 1 ) );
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
      try {
         receive_until( c, [ & ] { return logged == 2; } );
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         TEST_ASSERT( ( logged == 2 ) && ( delivered == 1 ) );
      }
      TEST_ASSERT( !c.take_notification_exception() );
      c.reset_notification_handler();
      c.read_and_dispatch_notifications();
      c.notify( "taopq_recursive" );
      TEST_ASSERT( ( logged == 3 ) && ( delivered == 2 ) );
      c.reset_log_handler();
      c.reset_notification_handler( "taopq_recursive" );
      c.unlisten( "taopq_recursive" );
   }

   void expect_logic_error( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
         return;
      }
   }

   void check_subscription( tao::pq::connection& c )
   {
      constexpr std::string_view channel = "taopq_subscription";
      int calls = 0;
      c.set_notification_handler( channel, [ & ]( const auto& ) { ++calls; } );
      const auto handler = c.notification_handler( channel );
      TEST_ASSERT( handler );

      const auto tr = c.transaction();
      expect_logic_error( [ & ] { c.listen( channel ); } );
      tr->rollback();
      TEST_ASSERT( c.notification_handler( channel ) == handler );
      c.notify( channel );
      TEST_ASSERT( calls == 0 );

      c.listen( channel );
      c.notify( channel );
      TEST_ASSERT( calls == 1 );
      c.unlisten( channel );
      TEST_ASSERT( c.notification_handler( channel ) == handler );
      c.notify( channel );
      TEST_ASSERT( calls == 1 );
      c.reset_notification_handler( channel );
   }

   void check_connection_operations( tao::pq::connection& c, tao::pq::connection& other )
   {
      const auto prepared = c.prepare( "notification_query", "SELECT 42" );
      bool delivered = false;
      c.set_notification_handler( "taopq_operations", [ & ]( const auto& ) { delivered = true; } );
      c.listen( "taopq_operations" );
      const auto original = c.notification_handler( "taopq_operations" );
      bool logged = false;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.notification = [ & ]( const auto& connection, const auto& ) {
         expect_logic_error( [ & ] { (void)connection.is_busy(); } );
         logged = true;
      };
      c.set_log_handler( log );
      c.set_notification_handler( [ & ]( const auto& ) {
         TEST_ASSERT( c.is_open() && c.is_idle() );
         TEST_ASSERT( c.pipeline_status() == tao::pq::pipeline_status::off );
         expect_logic_error( [ & ] { c.execute( "SELECT 1" ); } );
         expect_logic_error( [ & ] { (void)c.transaction(); } );
         expect_logic_error( [ & ] { (void)c.pipeline(); } );
         expect_logic_error( [ & ] { c.prepare( "forbidden", "SELECT 1" ); } );
         expect_logic_error( [ & ] { (void)c.quote_identifier( "name" ); } );
         expect_logic_error( [ & ] { (void)c.describe( prepared ); } );
         expect_logic_error( [ & ] { c.deallocate( prepared ); } );
         expect_logic_error( [ & ] { c.consume_input(); } );
         expect_logic_error( [ & ] { (void)c.try_flush(); } );
         expect_logic_error( [ & ] { c.listen( "taopq_operations" ); } );
         TEST_ASSERT( original == c.notification_handler( "taopq_operations" ) );
         expect_logic_error( [ & ] { c.unlisten( "taopq_operations" ); } );
         expect_logic_error( [ & ] { c.notify( "taopq_operations", "nested" ); } );
         TEST_ASSERT( other.execute( "SELECT 1" ).as< int >() == 1 );
         c.reset_notification_handler();
      } );
      other.notify( "taopq_operations" );
      receive_until( c, [ & ] { return delivered; } );
      TEST_ASSERT( logged && delivered && !c.notification_handler() );
      TEST_ASSERT( c.execute( prepared ).as< int >() == 42 );
      c.deallocate( prepared );
      c.reset_log_handler();
      c.reset_notification_handler( "taopq_operations" );
      c.unlisten( "taopq_operations" );
   }

   void check_transaction_operations( tao::pq::connection& c )
   {
      c.listen( "taopq_active" );
      {
         const auto tr = c.transaction();
         c.set_notification_handler( [ & ]( const auto& ) {
            expect_logic_error( [ & ] { tr->send( "SELECT 1" ); } );
            expect_logic_error( [ & ] { (void)tr->get_result(); } );
            expect_logic_error( [ & ] { (void)tr->subtransaction(); } );
            expect_logic_error( [ & ] { tr->commit(); } );
            tr->rollback();
         } );
         tr->execute( "NOTIFY taopq_active" );
         tr->commit();
         const auto failure = c.take_notification_exception();
         TEST_ASSERT( failure );
         expect_logic_error( [ & ] { std::rethrow_exception( failure ); } );
         c.reset_notification_handler();
      }
      {
         const auto pl = c.pipeline();
         bool delivered = false;
         c.set_notification_handler( "taopq_active", [ & ]( const auto& ) {
            expect_logic_error( [ & ] { pl->sync(); } );
            expect_logic_error( [ & ] { pl->send_flush_request(); } );
            expect_logic_error( [ & ] { pl->consume_sync(); } );
            expect_logic_error( [ & ] { pl->finish(); } );
            expect_logic_error( [ & ] { pl->set_chunk_mode( { .rows_per_chunk = 2 } ); } );
            delivered = true;
         } );
         pl->send( "NOTIFY taopq_active" );
         pl->sync();
         pl->send( "SELECT 42" );
         pl->sync();
         TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
         pl->consume_sync();
         TEST_ASSERT( delivered && !c.take_notification_exception() );
         TEST_ASSERT( pl->get_result().as< int >() == 42 );
         pl->consume_sync();
         pl->finish();
         c.reset_notification_handler( "taopq_active" );
      }
      c.unlisten( "taopq_active" );
   }

   void check_copy_operations( tao::pq::connection& c )
   {
      // Use the input callback to exercise explicit delivery while COPY is active.
      const auto during_input = [ & ]( const auto& check ) {
         bool checked = false;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.consume_input.before = [ & ]( const auto& ) {
            check();
            checked = true;
         };
         c.set_log_handler( log );
         c.read_and_dispatch_notifications();
         c.reset_log_handler();
         TEST_ASSERT( checked );
      };

      c.execute( "CREATE TEMP TABLE notification_copy (i INTEGER)" );
      tao::pq::table_writer writer( c.direct(), "COPY notification_copy FROM STDIN" );
      during_input( [ & ] {
         expect_logic_error( [ & ] { writer.insert( 1 ); } );
         expect_logic_error( [ & ] { writer.insert_raw( "2\n" ); } );
         expect_logic_error( [ & ] { (void)writer.finish(); } );
         expect_logic_error( [ & ] { writer.abort(); } );
      } );
      writer.insert( 42 );
      TEST_ASSERT( writer.finish() == 1 );

      tao::pq::table_reader reader( c.direct(), "COPY notification_copy TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      during_input( [ & ] {
         expect_logic_error( [ & ] { (void)reader.get_raw_data(); } );
         expect_logic_error( [ & ] { reader.cancel(); } );
      } );
      TEST_ASSERT( reader.has_row() && ( reader.row().as< int >() == 42 ) );
      TEST_ASSERT( !reader.get_row() );
   }

   void check_destructor_cleanup( tao::pq::connection_pool& pool )
   {
      const auto check = []( tao::pq::connection& c, auto& owner, const auto& configure ) {
         std::vector< std::string > events;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.invalidated = [ & ]( const auto& conn ) {
            TEST_ASSERT( !conn.is_open() );
            events.emplace_back( "invalidated" );
         };
         const auto failed = [ & ]( const auto& ) {
            TEST_ASSERT( std::current_exception() );
            events.emplace_back( "cleanup failed" );
         };
         configure( *log, failed );
         log->connection.consume_input.before = [ & ]( const auto& ) { owner.reset(); };
         log->connection.consume_input.result = []( const auto&, int ) { TEST_FAILED; };
         c.set_log_handler( log );
         try {
            c.read_and_dispatch_notifications();
            TEST_FAILED;
         }
         catch( const tao::pq::connection_error& ) {
            TEST_ASSERT( !owner && !c.is_open() );
         }
         c.reset_log_handler();
         TEST_ASSERT( events == std::vector< std::string >{ "invalidated", "cleanup failed" } );
         TEST_ASSERT( !c.take_notification_exception() );
      };

      const auto rollback = []( auto& log, const auto& failed ) {
         log.transaction.destructor_rollback_failed = failed;
         log.connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      };
      {
         const auto c = pool.connection();
         auto tr = c->transaction();
         check( *c, tr, rollback );
      }
      {
         const auto c = pool.connection();
         const auto parent = c->transaction();
         auto child = parent->subtransaction();
         child->execute( "CREATE TEMP TABLE notification_child (i INTEGER)" );
         check( *c, child, rollback );
         TEST_THROWS( parent->commit() );
      }
      {
         const auto c = pool.connection();
         auto reader = std::make_unique< tao::pq::table_reader >( c->direct(), "COPY (SELECT 1) TO STDOUT" );
         check( *c, reader, []( auto& log, const auto& failed ) {
            log.table_reader.destructor_cleanup_failed = failed;
            log.connection.get_copy_data.before = []( const auto& ) { TEST_FAILED; };
         } );
      }
      {
         const auto c = pool.connection();
         c->execute( "CREATE TEMP TABLE notification_abort (i INTEGER)" );
         auto writer = std::make_unique< tao::pq::table_writer >( c->direct(), "COPY notification_abort FROM STDIN" );
         check( *c, writer, []( auto& log, const auto& failed ) {
            log.table_writer.destructor_cleanup_failed = failed;
            log.connection.put_copy_end.before = []( const auto&, bool ) { TEST_FAILED; };
         } );
      }
      TEST_ASSERT( pool.statistics().total() == 0 );
   }

   void check_pipeline_destruction( const std::string& info, tao::pq::connection& sender )
   {
      for( const bool handler_throws : { false, true } ) {
         const auto c = tao::pq::connection::create( info );
         c->set_notification_handler( "taopq_destroy", []( const auto& ) { TEST_FAILED; } );
         c->listen( "taopq_destroy" );
         auto pipeline = c->pipeline();
         c->set_notification_handler( [ & ]( const auto& ) {
            const auto owner = std::move( pipeline );
            if( handler_throws ) {
               throw 42;
            }
         } );
         sender.notify( "taopq_destroy" );
         try {
            receive_until( *c, [ & ] { return !pipeline; } );
            TEST_FAILED;
         }
         catch( const tao::pq::connection_error& ) {
            TEST_ASSERT( !handler_throws );
         }
         catch( int error ) {
            TEST_ASSERT( handler_throws && ( error == 42 ) );
         }
         TEST_ASSERT( !pipeline && !c->is_open() );
      }
   }

   void check_delivery_lifetime( const std::string& info, tao::pq::connection& sender )
   {
      const auto check = [ & ]( const auto& deliver ) {
         auto c = tao::pq::connection::create( info );
         const std::weak_ptr< tao::pq::connection > lifetime = c;
         bool delivered = false;
         c->set_notification_handler( [ & ]( const auto& ) {
            c.reset();
            TEST_ASSERT( !lifetime.expired() );
         } );
         c->set_notification_handler( "taopq_lifetime", [ & ]( const auto& ) {
            TEST_ASSERT( !c && !lifetime.expired() );
            delivered = true;
         } );
         c->listen( "taopq_lifetime" );
         sender.notify( "taopq_lifetime" );
         {
            const auto listener = c;
            deliver( *listener, [ & ] { return delivered; } );
         }
         TEST_ASSERT( delivered && lifetime.expired() );
      };
      check( []( auto& c, const auto& done ) { receive_until( c, done ); } );
      check( []( auto& c, const auto& done ) {
         const auto end = input_deadline();
         while( !done() ) {
            wait_for_input( c, end );
            c.consume_input();
            c.dispatch_notifications();
         }
      } );
      check( []( auto& c, const auto& ) {
         wait_for_input( c );
         c.prepare( "lookup", "SELECT 1" );
      } );
   }

   void check_notification_timeout( tao::pq::connection& c, tao::pq::connection& sender )
   {
      using namespace std::chrono_literals;
      const auto key = sender.execute( "SELECT pg_backend_pid()" ).as< int >();
      c.listen( "taopq_timeout" );
      sender.notify( "taopq_timeout" );
      const auto poll = c.poll_callback();
      wait_for_input( c );

      // Keep the response pending until the first read has delivered the notification.
      const auto blocker = sender.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock($1::bigint)", key );
      bool delivered = false;
      bool waited_again = false;
      c.set_notification_handler( "taopq_timeout", [ & ]( const auto& ) {
         c.reset_timeout();
         blocker->commit();
         delivered = true;
      } );
      c.set_timeout( 1min );
      c.set_poll_callback( [ & ]( auto interest, auto ms ) {
         TEST_ASSERT( ( ms > 0ms ) && ( ms <= 1min ) );
         waited_again = delivered;
         return poll( interest, 5s );
      } );
      c.execute( "SELECT pg_advisory_xact_lock($1::bigint)", key );
      TEST_ASSERT( waited_again && !c.timeout() && !c.take_notification_exception() );
      c.reset_poll_callback();
      c.reset_notification_handler( "taopq_timeout" );
      c.unlisten( "taopq_timeout" );
   }

   void check_delivery_recovery( tao::pq::connection& c, tao::pq::connection& sender )
   {
      static_assert( noexcept( c.take_notification_exception() ) );
      constexpr std::string_view channel = "taopq_recovery";
      c.set_notification_handler( channel, []( const auto& n ) { throw std::runtime_error( n.payload() ); } );
      c.listen( channel );

      // A handler failure must neither consume a pipeline result nor mask a SQL error.
      const auto pl = c.pipeline();
      pl->send( "NOTIFY taopq_recovery, 'original'" );
      pl->sync();
      pl->send( "SELECT 1 / 0" );
      pl->sync();
      TEST_ASSERT( pl->get_result().status() == tao::pq::result_status::command_ok );
      pl->consume_sync();
      try {
         (void)pl->get_result();
         TEST_FAILED;
      }
      catch( const tao::pq::division_by_zero& e ) {
         TEST_ASSERT( e.sqlstate == "22012" );
      }
      pl->consume_sync();
      pl->finish();
      c.notify( channel, "ignored" );

      // Resume after each explicit failure without replaying the failed notification.
      std::vector< std::string > events;
      c.set_notification_handler( [ & ]( const auto& n ) {
         events.emplace_back( n.payload() );
         c.reset_notification_handler();
         throw 1;
      } );
      c.set_notification_handler( channel, [ & ]( const tao::pq::notification& n ) {
         events.emplace_back( n.payload() );
         c.set_notification_handler( channel, [ & ]( const tao::pq::notification& next ) { events.emplace_back( next.payload() ); } );
         throw 2;
      } );
      const auto tr = sender.transaction();
      tr->execute( "NOTIFY taopq_recovery, 'global'" );
      tr->execute( "NOTIFY taopq_recovery, 'channel'" );
      tr->execute( "NOTIFY taopq_recovery, 'resumed'" );
      tr->commit();

      const auto end = input_deadline();
      int failures = 0;
      while( events.size() < 3 ) {
         try {
            if( failures == 0 ) {
               c.consume_input();
               c.dispatch_notifications();
            }
            else {
               c.read_and_dispatch_notifications();
            }
         }
         catch( int error ) {
            ++failures;
            TEST_ASSERT( error == failures );
            continue;  // More notifications may already be buffered.
         }
         if( events.size() < 3 ) {
            wait_for_input( c, end );
         }
      }
      TEST_ASSERT( failures == 2 );
      TEST_ASSERT( events == std::vector< std::string >{ "global", "channel", "resumed" } );

      const auto failure = c.take_notification_exception();
      TEST_ASSERT( failure );
      try {
         std::rethrow_exception( failure );
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "original" );
      }
      TEST_ASSERT( !c.take_notification_exception() );
      c.notify( channel, "automatic" );
      TEST_ASSERT( ( events.size() == 4 ) && ( events.back() == "automatic" ) );
      c.reset_notification_handler( channel );
      c.unlisten( channel );
   }

   void check_exception_ownership( tao::pq::connection_pool& pool )
   {
      struct owning_failure
      {
         std::shared_ptr< tao::pq::connection > connection;
      };

      constexpr std::string_view channel = "taopq_ownership";
      auto c = pool.connection();
      const std::weak_ptr< tao::pq::connection > checkout = c;
      // Only the saved exception owns the checkout after the caller releases it.
      c->set_notification_handler( channel, [ checkout ]( const auto& ) { throw owning_failure{ checkout.lock() }; } );
      c->listen( channel );
      c->notify( channel );
      c->reset_notification_handler( channel );
      c.reset();
      TEST_ASSERT( !checkout.expired() && ( pool.statistics().borrowed == 1 ) );
      {
         c = checkout.lock();
         TEST_ASSERT( c );
         const auto failure = c->take_notification_exception();
         c.reset();
         TEST_ASSERT( failure && !checkout.expired() );
         try {
            std::rethrow_exception( failure );
         }
         catch( const owning_failure& e ) {
            TEST_ASSERT( e.connection == checkout.lock() );
            TEST_ASSERT( !e.connection->take_notification_exception() );
         }
      }
      TEST_ASSERT( checkout.expired() && ( pool.statistics().idle == 1 ) );

      // An exception with an owned payload and a weak reference can outlive the checkout.
      struct payload_failure
      {
         std::string payload;
         std::weak_ptr< tao::pq::connection > connection;
      };
      c = pool.try_borrow_idle();
      TEST_ASSERT( c );
      c->set_notification_handler( channel, [ weak = std::weak_ptr( c ) ]( const auto& n ) {
         throw payload_failure{ n.payload(), weak };
      } );
      c->notify( channel, "copied" );
      const auto failure = c->take_notification_exception();
      TEST_ASSERT( failure );
      c->unlisten( channel );
      c.reset();
      TEST_ASSERT( pool.statistics().idle == 1 );
      try {
         std::rethrow_exception( failure );
      }
      catch( const payload_failure& e ) {
         TEST_ASSERT( ( e.payload == "copied" ) && e.connection.expired() );
      }
   }

   void check_pooled_delivery( tao::pq::connection_pool& pool, tao::pq::connection& sender )
   {
      constexpr std::string_view channel = "taopq_delivery";
      auto c = pool.connection();
      const auto backend = c->execute( "SELECT pg_backend_pid()" ).as< int >();
      const std::weak_ptr< tao::pq::connection > checkout = c;
      std::weak_ptr< int > saved;
      c->set_notification_handler( channel, [ & ]( const auto& ) {
         const auto state = std::make_shared< int >( 42 );
         saved = state;
         throw std::shared_ptr( state );
      } );
      c->listen( channel );
      c->notify( channel );
      TEST_ASSERT( !saved.expired() );

      int calls = 0;
      c->set_notification_handler( [ & ]( const auto& ) { c.reset(); } );
      c->set_notification_handler( channel, [ & ]( const auto& ) {
         ++calls;
         if( calls == 1 ) {
            TEST_ASSERT( !c && !checkout.expired() );
            TEST_ASSERT( ( pool.statistics().borrowed == 1 ) && !pool.try_borrow_idle() );
            throw 42;
         }
      } );
      const auto snapshot = c->notification_handler( channel );
      TEST_ASSERT( snapshot && !saved.expired() );
      sender.notify( channel );
      // Keep the catch local so Clang can follow the backend check after the expected exception.
      const auto receive = [ & ] {
         try {
            const auto listener = c;
            receive_until( *listener, [ & ] { return !c; } );
            TEST_FAILED;
         }
         catch( int error ) {
            TEST_ASSERT( error == 42 );
         }
      };
      receive();
      TEST_ASSERT( checkout.expired() && saved.expired() );
      const auto next = pool.try_borrow_idle();
      TEST_ASSERT( next && ( next->execute( "SELECT pg_backend_pid()" ).as< int >() == backend ) );
      TEST_ASSERT( !next->notification_handler() && !next->notification_handler( channel ) );
      TEST_ASSERT( !next->take_notification_exception() );

      // The subscription belongs to the backend, but callbacks belong to the checkout.
      next->set_notification_handler( channel, [ snapshot ]( const auto& n ) {
         ( *snapshot )( n );
         throw 7;
      } );
      next->notify( channel );
      const auto failure = next->take_notification_exception();
      TEST_ASSERT( failure && ( calls == 2 ) );
      try {
         std::rethrow_exception( failure );
      }
      catch( int error ) {
         TEST_ASSERT( error == 7 );
      }
      next->unlisten( channel );
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();
      check_handler_getters( connection_string );
      const auto connection = tao::pq::connection::create( connection_string );
      check_destructor_cleanup( *tao::pq::connection_pool::create( connection_string ) );
      check_pipeline_destruction( connection_string, *connection );
      check_delivery_lifetime( connection_string, *connection );
      check_recursive_delivery( *tao::pq::connection::create( connection_string ), *connection );
      check_subscription( *connection );
      check_connection_operations( *connection, *tao::pq::connection::create( connection_string ) );
      check_transaction_operations( *connection );
      check_copy_operations( *connection );
      check_channel_delivery( *connection, *tao::pq::connection::create( connection_string ) );
      check_notify_parameters( *connection );
      check_notification_logging( connection );
      check_self_removal( *connection );
      check_handler_snapshots( *connection );
      check_self_replacement( *connection );
      check_registration( *connection );
      check_commit_notifications( connection );
      check_notification_timeout( *connection, *tao::pq::connection::create( connection_string ) );
      check_delivery_recovery( *connection, *tao::pq::connection::create( connection_string ) );
      check_exception_ownership( *tao::pq::connection_pool::create( connection_string ) );
      check_pooled_delivery( *tao::pq::connection_pool::create( connection_string ), *connection );

      TEST_EXECUTE( connection->set_notification_handler( handle_notification ) );
      TEST_EXECUTE( connection->set_notification_handler( "FOO", handle_foo_notification ) );
      TEST_EXECUTE( connection->listen( "FOO" ) );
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
      TEST_EXECUTE( connection->read_and_dispatch_notifications() );
      TEST_ASSERT( counter == 2 );

      TEST_ASSERT( connection->notification_handler() );
      TEST_EXECUTE( connection->reset_notification_handler() );
      TEST_ASSERT( !connection->notification_handler() );

#ifdef _WIN32
      closesocket( connection->socket() );
#else
      close( connection->socket() );
#endif

      TEST_THROWS( connection->read_and_dispatch_notifications() );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
