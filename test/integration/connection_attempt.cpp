// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/connection_parameters.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/exception.hpp>

namespace
{
   using namespace tao::pq;

   static_assert( !std::is_default_constructible_v< connection_attempt > );
   static_assert( !std::is_copy_constructible_v< connection_attempt > );
   static_assert( !std::is_copy_assignable_v< connection_attempt > );
   static_assert( std::is_nothrow_move_constructible_v< connection_attempt > );
   static_assert( std::is_nothrow_move_assignable_v< connection_attempt > );
   static_assert( std::is_nothrow_destructible_v< connection_attempt > );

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

   void check_inactive( connection_attempt& attempt )
   {
      reject< std::logic_error >( [ & ] { return attempt.socket(); } );
      reject< std::logic_error >( [ & ] { return attempt.wait_for_write(); } );
      reject< std::logic_error >( [ & ] { return attempt.poll(); } );
   }

   auto finish( connection_attempt& attempt ) -> std::shared_ptr< connection >
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         const auto fd = attempt.socket();
         const bool write = attempt.wait_for_write();
         TEST_ASSERT( fd >= 0 );
         TEST_ASSERT( PQsocketPoll( fd, !write, write, deadline ) == 1 );
         if( auto c = attempt.poll() ) {
            check_inactive( attempt );
            TEST_ASSERT( c->is_idle() );
            TEST_ASSERT( PQisnonblocking( c->underlying_raw_ptr() ) == 1 );
            return c;
         }
      }
   }

   void run()
   {
      const auto info = internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      const auto before = std::chrono::steady_clock::now();
      auto first = connection::connect_start( std::string( info ) );
      const auto after = std::chrono::steady_clock::now();
      TEST_ASSERT( first.wait_for_write() );
      const auto socket = first.socket();
      auto second = std::move( first );
      check_inactive( first );
      auto attempt = connection::connect_start( info );
      attempt = std::move( second );
      check_inactive( second );
      TEST_ASSERT( attempt.socket() == socket );
      const auto c = finish( attempt );
      TEST_ASSERT( before <= c->created_at() && c->created_at() <= after );
      TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );

      auto params = internal::test_parameters( info, { { "dbname", "taopq_unknown_option=1" } } );
      params.add( "dbname", c->database() );
      params.add( "application_name", "async" );
      auto named = connection::connect_start( params );
      params.add( "application_name", "changed" );
      TEST_ASSERT( finish( named )->execute( "SHOW application_name" ).as< std::string >() == "async" );

      reject< std::invalid_argument >( [ & ] { return connection::connect_start( info + '\0' ); } );
      reject< connection_error >( [] { return connection::connect_start( "taopq_unknown_option=1" ); } );
      reject< connection_error >( [] { return connection::connect_start( { { "taopq_unknown_option", "1" } } ); } );

      // Exercise both a server startup error and taoPQ's post-connect validation.
      for( const auto* encoding : { "taopq_invalid_encoding", "LATIN1" } ) {
         params.add( "client_encoding", encoding );
         auto failed = connection::connect_start( params );
         reject< connection_error >( [ & ] { return finish( failed ); } );
         check_inactive( failed );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
