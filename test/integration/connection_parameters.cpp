// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/connection_parameters.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   void reject( const auto& open )
   {
      try {
         (void)open();
         TEST_FAILED;
      }
      catch( const connection_error& ) {
      }
   }

   void check_failed_pool( connection_pool& pool )
   {
      reject( [ & ] { return pool.connection(); } );
      TEST_ASSERT( pool.statistics().total() == 0 );
      reject( [ & ] { return pool.add_connection(); } );
      TEST_ASSERT( pool.statistics().total() == 0 );
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto base = internal::test_parameters( info );
      auto params = base;
      params.add( "application_name", "first" );
      constexpr std::string_view expected = R"(test 'quoted' \ path = "value")";
      {
         char keyword[ 32 ] = "application_name";
         std::string value( expected );
         value += "ignored";
         params.add( keyword, std::string_view( value ).substr( 0, expected.size() ) );
         keyword[ 0 ] = 'x';
         value.clear();
      }
      params.add( "application_name", "" );
      const auto c = connection::create( params );
      TEST_ASSERT( PQisnonblocking( c->underlying_raw_ptr() ) == 1 );
      TEST_ASSERT( c->execute( "SHOW application_name" ).as< std::string >() == expected );

      // If the first dbname were expanded, libpq would reject the unknown option.
      auto literal = internal::test_parameters( info, { { "dbname", "taopq_unknown_option=1" } } );
      literal.add( "dbname", c->database() );
      TEST_ASSERT( connection::create( literal )->is_open() );

      auto utf8 = base;
      const std::string name = "caf\xc3\xa9";
      utf8.add( "application_name", name );
      const auto named = connection::create( utf8 );
      // PostgreSQL may sanitize non-ASCII characters in SHOW application_name.
      const std::unique_ptr< PQconninfoOption, decltype( &PQconninfoFree ) > options( PQconninfo( named->underlying_raw_ptr() ), &PQconninfoFree );
      TEST_ASSERT( options );
      bool found = false;
      for( auto* option = options.get(); option->keyword; ++option ) {
         if( std::string_view( option->keyword ) == "application_name" ) {
            TEST_ASSERT( option->val && ( name == option->val ) );
            found = true;
         }
      }
      TEST_ASSERT( found );

      unsigned initialized = 0;
      unsigned validated = 0;
      connection_pool_options config;
      config.validate = [ & ]( const connection& candidate ) {
         ++validated;
         return candidate.is_open();
      };
      config.initialize = [ & ]( connection& candidate ) {
         ++initialized;
         TEST_ASSERT( candidate.execute( "SHOW application_name" ).as< std::string >() == expected );
      };
      config.max_connections = 2;
      const auto pool = connection_pool::create( params, config );
      params.add( "application_name", "changed" );
      TEST_ASSERT( ( initialized == 0 ) && ( pool->statistics().idle == 0 ) );
      TEST_ASSERT( pool->add_connection() );
      const auto changed = connection_pool::create( std::move( params ) );
      params = {};
      TEST_ASSERT( changed->connection()->execute( "SHOW application_name" ).as< std::string >() == "changed" );
      const auto first = pool->connection();
      const auto second = pool->connection();
      TEST_ASSERT( ( initialized == 2 ) && ( validated >= 2 ) );
      TEST_ASSERT( first->execute( "SHOW application_name" ).as< std::string >() == expected );
      TEST_ASSERT( second->execute( "SHOW application_name" ).as< std::string >() == expected );

      auto encoding = base;
      encoding.add( "client_encoding", "LATIN1" );
      config.initialize = []( connection& ) { TEST_FAILED; };
      config.max_connections = 1;
      reject( [ & ] { return connection::create( encoding ); } );
      check_failed_pool( *connection_pool::create( encoding, config ) );
      reject( [] { return connection::create( { { "taopq_unknown_option", "1" } } ); } );
      check_failed_pool( *connection_pool::create( { { "taopq_unknown_option", "1" } }, config ) );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
