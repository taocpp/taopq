// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   static_assert( std::is_nothrow_destructible_v< tao::pq::connection > );
   static_assert( !std::is_copy_constructible_v< tao::pq::connection > );
   static_assert( !std::is_move_constructible_v< tao::pq::connection > );

   // LCOV_EXCL_START
   auto my_poll( const int /*unused*/, const bool /*unused*/, const int /*unused*/ ) -> tao::pq::poll::status
   {
      std::unreachable();
   }
   // LCOV_EXCL_STOP

   void check_encoding_failure( const std::string& info, const std::string_view parameter )
   {
      const auto reject = [ parameter ]( const auto& open ) {
         try {
            std::ignore = open();
            TEST_FAILED;
         }
         catch( const tao::pq::connection_error& e ) {
            const std::string_view message = e.what();
            TEST_ASSERT( message.contains( parameter ) );
            TEST_ASSERT( message.contains( "UTF8" ) );
         }
      };
      reject( [ & ] { return tao::pq::connection::create( info ); } );

      tao::pq::connection_pool_options options;
      options.initialize = []( tao::pq::connection& ) { TEST_FAILED; };
      const auto pool = tao::pq::connection_pool::create( info, options );
      reject( [ & ] { return pool->connection(); } );
      TEST_ASSERT( pool->statistics().total() == 0 );
      reject( [ & ] { return pool->add_connection(); } );
      TEST_ASSERT( pool->statistics().total() == 0 );
   }

   void check_encodings( const std::string& info )
   {
      const bool uri = info.starts_with( "postgresql://" ) || info.starts_with( "postgres://" );
      const auto separator = uri ? ( info.contains( '?' ) ? "&" : "?" ) : " ";
      check_encoding_failure( info + separator + "client_encoding=LATIN1", "client_encoding" );

      const auto other = tao::pq::internal::getenv( "TAOPQ_TEST_NON_UTF8_DATABASE", "" );
      if( !other.empty() ) {
         check_encoding_failure( other, "server_encoding" );
      }
   }

   void check_metadata( tao::pq::connection& conn )
   {
      const auto& c = std::as_const( conn );
      static_assert( noexcept( c.backend_pid() ) && noexcept( c.server_version() ) && noexcept( c.protocol_version() ) && noexcept( c.ssl_in_use() ) );
      static_assert( std::same_as< decltype( c.ssl_attribute( "cipher" ) ), std::optional< std::string > > );
      static_assert( std::same_as< decltype( c.ssl_attribute_names() ), std::vector< std::string > > );
      static_assert( std::same_as< decltype( c.database() ), std::string > );
      static_assert( std::same_as< decltype( c.user() ), std::string > );
      static_assert( std::same_as< decltype( c.host() ), std::string > );
      static_assert( std::same_as< decltype( c.host_address() ), std::string > );
      static_assert( std::same_as< decltype( c.port() ), std::string > );
      static_assert( std::same_as< decltype( c.parameter_status( "TimeZone" ) ), std::optional< std::string > > );

      const auto pid = conn.execute( "SELECT pg_backend_pid()" ).as< int >();
      const auto version = conn.execute( "SHOW server_version_num" ).as< int >();
      const auto database = conn.execute( "SELECT current_database()" ).as< std::string >();
      const auto timezone = conn.execute( "SHOW TimeZone" ).as< std::string >();
      auto* raw = conn.underlying_raw_ptr();
      const auto tr = conn.transaction();
      tr->send( "SELECT 42" );
      // All of these lookups must leave the pending result alone.
      TEST_ASSERT( c.backend_pid() == pid );
      TEST_ASSERT( c.server_version() == version );
      TEST_ASSERT( c.protocol_version() == PQprotocolVersion( raw ) );
      TEST_ASSERT( c.ssl_in_use() == ( PQsslInUse( raw ) != 0 ) );
      TEST_ASSERT( !c.ssl_attribute( "taopq_unknown_attribute" ) );
      TEST_ASSERT( c.ssl_attribute( std::string_view( "cipher!", 6 ) ) == c.ssl_attribute( "cipher" ) );
      const auto names = c.ssl_attribute_names();
      const auto* native = PQsslAttributeNames( raw );
      for( const auto& name : names ) {
         TEST_ASSERT( native && *native && name == *native );
         ++native;
         const auto* value = PQsslAttribute( raw, name.c_str() );
         const auto attribute = c.ssl_attribute( name );
         TEST_ASSERT( value ? attribute == value : !attribute );
      }
      TEST_ASSERT( !native || !*native );
      if( c.ssl_in_use() ) {
         TEST_ASSERT( !names.empty() );
         TEST_ASSERT( c.ssl_attribute( "protocol" ) );
         TEST_ASSERT( c.ssl_attribute( "cipher" ) );
      }
      TEST_ASSERT( c.database() == database );
      TEST_ASSERT( c.user() == PQuser( raw ) );
      TEST_ASSERT( c.host() == PQhost( raw ) );
      TEST_ASSERT( c.host_address() == PQhostaddr( raw ) );
      TEST_ASSERT( c.port() == PQport( raw ) );
      TEST_ASSERT( c.parameter_status( "TimeZone" ) == timezone );
      TEST_ASSERT( !c.parameter_status( "taopq.unknown" ) );
      TEST_ASSERT( !c.parameter_status( "" ) );
      TEST_ASSERT( tr->get_result().as< int >() == 42 );

      const auto original = c.parameter_status( "application_name" );
      tr->execute( "SET LOCAL application_name = 'taopq metadata'" );
      const auto snapshot = c.parameter_status( "application_name" );
      tr->execute( "SET LOCAL application_name = ''" );
      TEST_ASSERT( c.parameter_status( "application_name" ) == "" );
      tr->rollback();
      TEST_ASSERT( c.parameter_status( "application_name" ) == original );
      TEST_ASSERT( snapshot == "taopq metadata" );
   }

   void check_error_message( const std::string& info )
   {
      auto c = tao::pq::connection::create( info );
      static_assert( std::same_as< decltype( std::as_const( *c ).error_message() ), std::string > );
      static_assert( !noexcept( std::declval< const tao::pq::connection& >().error_message() ) );
      TEST_ASSERT( c->error_message().empty() );

      // Produce a localized libpq diagnostic without sending a command.
      TEST_ASSERT( PQsendQuery( c->underlying_raw_ptr(), nullptr ) == 0 );
      const std::string expected = PQerrorMessage( c->underlying_raw_ptr() );
      const auto& saved = c->error_message();
      TEST_ASSERT( !expected.empty() && saved == expected );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( c->error_message().empty() && saved == expected );
      c.reset();
      TEST_ASSERT( saved == expected );
   }

   void check_closed_metadata( const tao::pq::connection& c )
   {
      TEST_ASSERT( !c.is_open() );
      TEST_ASSERT( c.error_message().empty() );
      TEST_ASSERT( c.backend_pid() == 0 );
      TEST_ASSERT( c.server_version() == 0 );
      TEST_ASSERT( c.protocol_version() == 0 );
      TEST_ASSERT( !c.ssl_in_use() );
      TEST_ASSERT( c.ssl_attribute_names().empty() );
      TEST_ASSERT( !c.ssl_attribute( "library" ) );
      TEST_ASSERT( c.database().empty() );
      TEST_ASSERT( c.user().empty() );
      TEST_ASSERT( c.host().empty() );
      TEST_ASSERT( c.host_address().empty() );
      TEST_ASSERT( c.port().empty() );
      TEST_ASSERT( !c.parameter_status( "server_encoding" ) );
   }

   void run()
   {
      using namespace std::chrono_literals;

      // connection_string must be valid
      TEST_THROWS( tao::pq::connection::create( "=" ) );

      // connection_string must reference an existing and accessible database
      TEST_THROWS( tao::pq::connection::create( "dbname=DOES_NOT_EXIST" ) );

      // open a connection
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      check_encodings( connection_string );
      const auto connection = tao::pq::connection::create( connection_string );
      check_metadata( *connection );
      connection->set_timeout( 1s );

      check_error_message( connection_string );

      // execute an SQL statement
      connection->execute( "DROP TABLE IF EXISTS tao_connection_test" );

      TEST_THROWS( connection->direct()->get_result() );

      // execution of empty statements fails
      TEST_THROWS( connection->execute( "" ) );

      // execution of invalid statements fails
      TEST_THROWS( connection->execute( "FOO BAR BAZ" ) );

      // a prepared statement's name must be a valid C++ identifier
      TEST_THROWS( connection->prepare( "", "DROP TABLE IF EXISTS tao_connection_test" ) );
      TEST_THROWS( connection->prepare( "0drop_table", "DROP TABLE IF EXISTS tao_connection_test" ) );
      TEST_THROWS( connection->prepare( "drop table", "DROP TABLE IF EXISTS tao_connection_test" ) );

      // prepare a statement
      const auto drop_table = connection->prepare( "drop_table", "DROP TABLE IF EXISTS tao_connection_test" );

      // execute a prepared statement
      connection->execute( drop_table );

      // statements must consume all parameters
      TEST_THROWS( connection->execute( drop_table, 42 ) );

      // a statement which is not a query does not return "affected rows"
      TEST_ASSERT( connection->execute( drop_table ).columns() == 0 );

      // deallocate a prepared statement
      connection->deallocate( drop_table );

      // no longer possible
      TEST_THROWS( connection->execute( drop_table ) );

      // Closing an already closed statement succeeds.
      connection->deallocate( drop_table );

      // deallocate must get a valid name
      TEST_THROWS( connection->deallocate( "FOO BAR" ) );

      // test that prepared statement names are case sensitive
      const auto lower = connection->prepare( "a", "SELECT 1" );
      const auto upper = connection->prepare( "A", "SELECT 2" );

      TEST_THROWS( connection->prepare( "a", "SELECT 2" ) );

      TEST_ASSERT_MESSAGE( "checking prepared statement 'a'", connection->execute( lower ).as< int >() == 1 );

      connection->deallocate( "a" );

      TEST_ASSERT_MESSAGE( "checking prepared statement 'A'", connection->execute( upper ).as< int >() == 2 );

      connection->prepare( "a", "SELECT 3" );

      TEST_ASSERT_MESSAGE( "checking prepared statement 'a'", connection->execute( lower ).as< int >() == 3 );
      TEST_ASSERT_MESSAGE( "checking prepared statement 'A'", connection->execute( upper ).as< int >() == 2 );

      connection->deallocate( "A" );

      TEST_ASSERT_MESSAGE( "checking prepared statement 'a'", connection->execute( lower ).as< int >() == 3 );

      connection->prepare( "A", "SELECT 4" );

      TEST_ASSERT_MESSAGE( "checking prepared statement 'a'", connection->execute( lower ).as< int >() == 3 );
      TEST_ASSERT_MESSAGE( "checking prepared statement 'A'", connection->execute( upper ).as< int >() == 4 );

      // create a test table
      connection->execute( "CREATE TABLE tao_connection_test ( a INTEGER PRIMARY KEY, b INTEGER )" );

      // a DELETE statement does not yield a result set
      TEST_ASSERT( connection->execute( "DELETE FROM tao_connection_test" ).columns() == 0 );

      // out of range access throws
      const auto empty_result = connection->execute( "SELECT * FROM tao_connection_test" );
      TEST_THROWS( empty_result.at( 0 ) );

      // insert some data
      connection->execute( "INSERT INTO tao_connection_test VALUES ( 1, 42 )" );

      TEST_THROWS( connection->execute( "COPY tao_connection_test ( a, b ) TO STDOUT" ) );
      TEST_THROWS( connection->execute( "COPY tao_connection_test ( a, b ) FROM STDIN" ) );

      // read data
      const auto selected = connection->execute( "SELECT b FROM tao_connection_test WHERE a = 1" );
      TEST_ASSERT( selected[ 0 ][ 0 ].get() == std::string( "42" ) );

      TEST_THROWS( connection->execute( "SELECT $1" ) );
      TEST_THROWS( connection->execute( "SELECT $1", "One", "Two" ) );

      TEST_THROWS( connection->execute( "SELECT $1", "" ).as< tao::pq::binary >() );
      TEST_THROWS( connection->execute( "SELECT $1", "\\" ).as< tao::pq::binary >() );
      TEST_THROWS( connection->execute( "SELECT $1", "\\xa" ).as< tao::pq::binary >() );
      TEST_THROWS( connection->execute( "SELECT $1", "\\xa." ).as< tao::pq::binary >() );

      {
         const auto current_callback = [ & ] {
            const auto* target = connection->poll_callback().target< tao::pq::poll::callback* >();
            TEST_ASSERT( target != nullptr );
            return *target;
         };
         const auto old_cb = current_callback();
         TEST_ASSERT( old_cb != nullptr );
         TEST_ASSERT( old_cb != &my_poll );
         connection->set_poll_callback( my_poll );
         TEST_ASSERT( current_callback() == &my_poll );
         connection->reset_poll_callback();
         TEST_ASSERT( current_callback() == old_cb );

         connection->set_poll_callback( my_poll );
         connection->set_poll_callback( nullptr );
         TEST_ASSERT( current_callback() == old_cb );
         connection->set_poll_callback( my_poll );
         const std::function< tao::pq::poll::callback > empty;
         connection->set_poll_callback( empty );
         TEST_ASSERT( current_callback() == old_cb );

         connection->set_poll_callback( my_poll );
         connection->set_poll_callback( {} );
         TEST_ASSERT( current_callback() == old_cb );
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }

      connection->reset_timeout();
      {
         const auto tr = connection->direct();
         tr->send( "SELECT 42" );
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.poll.result = []( const auto&, int, auto ) { TEST_FAILED; };
         connection->set_log_handler( log );
         connection->set_poll_callback( []( int, bool, int ) { return static_cast< tao::pq::poll::status >( 255 ); } );
         try {
            std::ignore = tr->get_result();
            TEST_FAILED;
         }
         catch( const std::invalid_argument& ) {
            TEST_ASSERT( connection->is_open() );
            TEST_ASSERT( !connection->is_idle() );
         }
         connection->reset_poll_callback();
         connection->reset_log_handler();
         TEST_ASSERT( tr->get_result().as< int >() == 42 );
         tr->commit();
      }

      TEST_EXECUTE( connection->execute( "SELECT pg_sleep( 0.2 )" ) );

      connection->set_timeout( 100ms );
      TEST_THROWS( connection->execute( "SELECT pg_sleep( .2 )" ) );
      check_closed_metadata( *connection );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
