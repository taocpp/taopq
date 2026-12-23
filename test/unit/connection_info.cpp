// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <concepts>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include <tao/pq/connection.hpp>
#include <tao/pq/connection_parameters.hpp>
#include <tao/pq/connection_pool.hpp>

namespace
{
   using namespace tao::pq;

   static_assert( std::copyable< connection_parameters > );
   static_assert( requires( const connection_parameters& params, connection_pool_options options ) {
      connection::create( {} );
      connection::create( { { "dbname", "test" } } );
      connection::create( { { "host", "localhost" }, { "dbname", "test" } } );
      connection::create( params );
      connection::create( "postgresql://localhost/test" );
      connection_pool::create( {}, options );
      connection_pool::create( { { "dbname", "test" } } );
      connection_pool::create( { { "dbname", "test" }, { "port", "5432" } }, options );
      connection_pool::create( params, options );
      connection_pool::create( "postgresql://localhost/test", options );
   } );

   void check_invalid( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::invalid_argument& e ) {
         TEST_ASSERT( !std::string_view( e.what() ).contains( "secret" ) );
      }
   }

   void check_parameters()
   {
      using namespace std::string_view_literals;
      connection_parameters params;
      TEST_ASSERT( params.empty() && params.size() == 0 );
      params.add( "dbname", std::string_view{} );
      const auto reject = [ & ]( auto&& text ) {
         check_invalid( [ & ] { params.add( text, "secret" ); } );
         check_invalid( [ & ] { params.add( "secret", text ); } );
      };
      const char* missing = nullptr;
      char unterminated[] = { 'a', 'b' };
      reject( missing );
      reject( unterminated );
      reject( "secret\0suffix" );
      reject( "secret\0suffix"sv );
      reject( std::string( "secret\0", 7 ) );
      check_invalid( [ & ] { params.add( "", "secret" ); } );
      check_invalid( [] { (void)connection_pool::create( { { "host", "secret\0suffix" } } ); } );
      TEST_ASSERT( params.size() == 1 );
      char buffer[ 16 ] = "dbname";
      params.add( buffer, std::string_view( unterminated, 2 ) );
      auto copy = params;
      std::string alias( 64, 'x' );
      copy.add( std::move( alias ), std::string_view( alias ) );
      TEST_ASSERT( alias == std::string( 64, 'x' ) );
      const auto moved = std::move( copy );
      TEST_ASSERT( moved.size() == 3 && params.size() == 2 );
      TEST_ASSERT( connection_pool::create( {} )->empty() );
      TEST_ASSERT( connection_pool::create( moved )->empty() );
   }
}  // namespace

auto main() -> int
{
   using namespace std::string_literals;
   check_parameters();
   // An unknown option also prevents a network attempt if validation regresses.
   for( const auto& info : { "taopq_unknown_option=secret\0dbname=test"s, "taopq_unknown_option=secret\0"s } ) {
      check_invalid( [ & ] { (void)tao::pq::connection::create( info ); } );
      check_invalid( [ & ] { (void)tao::pq::connection_pool::create( info ); } );
   }
   TEST_ASSERT( tao::pq::connection_pool::create( "" )->empty() );
   TEST_ASSERT( tao::pq::connection_pool::create( "dbname=test" )->empty() );
   return 0;
}
