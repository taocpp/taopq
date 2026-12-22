// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/exception.hpp>

#include "utils/macros.hpp"

#include <concepts>
#include <memory>
#include <string_view>
#include <tuple>
#include <typeinfo>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>

namespace
{
   using namespace tao::pq;

   static_assert( std::derived_from< connection_error, error > );
   static_assert( !std::derived_from< connection_error, sql_error > );
   static_assert( std::derived_from< connection_exception, sql_error > );
   static_assert( !std::derived_from< connection_exception, connection_error > );
   static_assert( !std::constructible_from< connection_exception, const char* > );

   template< typename Exception >
   void check_state( const std::string_view state )
   {
      try {
         internal::throw_sqlstate( "test message", state );
      }
      catch( const connection_exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
         TEST_ASSERT( e.sqlstate == state );
         TEST_ASSERT( std::string_view( e.what() ) == "test message" );
      }
   }

   void check_no_state( const auto& operation, const std::string_view message )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( error ) );
         TEST_ASSERT( e.what() == message );
      }
   }
}  // namespace

auto main() -> int
{
   // libpq rejects this connection string before contacting a server.
   try {
      std::ignore = connection::create( "=" );
      TEST_FAILED;
   }
   catch( const connection_error& e ) {
      TEST_ASSERT( !std::string_view( e.what() ).empty() );
   }

   check_state< connection_exception >( "08000" );
   check_state< connection_exception >( "08ZZZ" );
   check_state< sqlclient_unable_to_establish_sqlconnection >( "08001" );
   check_state< connection_does_not_exist >( "08003" );
   check_state< sqlserver_rejected_establishment_of_sqlconnection >( "08004" );
   check_state< connection_failure >( "08006" );
   check_state< transaction_resolution_unknown >( "08007" );
   check_state< protocol_violation >( "08P01" );

   const std::unique_ptr< PGresult, decltype( &PQclear ) > result( PQmakeEmptyPGresult( nullptr, PGRES_FATAL_ERROR ), &PQclear );
   TEST_ASSERT( result );
   check_no_state( [ & ] { internal::throw_sqlstate( result.get() ); }, PQresultErrorMessage( result.get() ) );
   for( const auto* state : { "", "0", "080000", "08!00" } ) {
      check_no_state( [ state ] { internal::throw_sqlstate( "test message", state ); }, "test message" );
   }
   return 0;
}
