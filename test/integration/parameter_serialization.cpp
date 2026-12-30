// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/parameter_types.hpp"
#include "utils/run.hpp"

#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace example
{
   using sql_only = number< false, false >;
   using with_array = number< true, false >;
   using with_copy = number< false, true >;
   using both = number< true, true >;
}  // namespace example

namespace
{
   using namespace example;
   namespace pq = tao::pq;

   void check_adapter_snapshots( pq::connection& c )
   {
      using text = converted< std::string >;

      pq::parameter< 3 > snapshot;
      {
         const converted< text > first{ text{ "short" } };
         const record< std::string > second{ "aggregate" };
         const auto last = std::optional{ text{ std::string( 4096, 'z' ) } };
         pq::parameter< 3 > source( first, second );
         source.bind( last );
         snapshot = source;
      }
      const auto moved = std::move( snapshot );
      TEST_ASSERT( snapshot.empty() );
      TEST_ASSERT( c.execute( "SELECT $1::text = 'short' AND $2::text = 'aggregate' AND $3::text = repeat('z', 4096)", moved ).as< bool >() );
   }

   void check_composite_snapshots( pq::connection& c )
   {
      using input = std::optional< mixed >;
      const auto sql = "SELECT encode($1, 'hex'), $2, $3, $4::int4";
      const auto check = []( const pq::result& rows ) {
         TEST_ASSERT( ( rows.type( 1 ) == pq::oid::int4 ) && ( rows.type( 2 ) == pq::oid::bytea ) );
         TEST_ASSERT( rows[ 0 ].get< std::string >( 0 ) == "610062" );
         TEST_ASSERT( rows[ 0 ].get< int >( 1 ) == 42 );
         TEST_ASSERT( rows[ 0 ].is_null( 2 ) && rows[ 0 ].is_null( 3 ) );
      };

      pq::parameter< 4 > params;
      pq::parameter< 4 > nested;
      {
         input value( std::in_place );
         check( c.execute( sql, value, input{} ) );
         params.bind( value, input{} );
         const auto row = std::pair{ std::tie( value ), input{} };
         check( c.execute( sql, row ) );
         nested.bind( row );
         value->bytes.fill( 'x' );
      }
      check( c.execute( sql, params ) );
      check( c.execute( sql, nested ) );
   }

   void run()
   {
      const auto c = pq::connection::create( pq::internal::test_database() );
      check_adapter_snapshots( *c );
      check_composite_snapshots( *c );
      const auto sql = "SELECT $1::int + $2::int + $3::int + $4::int";
      TEST_ASSERT( c->execute( sql, sql_only{ 1 }, with_array{ 2 }, with_copy{ 3 }, both{ 4 } ).as< int >() == 10 );
      const pq::parameter<> params( sql_only{ 1 }, with_array{ 2 }, with_copy{ 3 }, both{ 4 } );
      TEST_ASSERT( c->execute( sql, params ).as< int >() == 10 );
      TEST_ASSERT( c->execute( "SELECT $1::int + $2::int", incomplete_copy{ 1, { 2 } } ).as< int >() == 3 );

      using chained = converted< converted< both > >;
      const chained number{ converted< both >{ both{ 42 } } };
      TEST_ASSERT( c->execute( "SELECT $1::int", number ).as< int >() == 42 );
      const pq::parameter<> bound( number );
      TEST_ASSERT( c->execute( "SELECT $1::int", bound ).as< int >() == 42 );

      using integers = std::vector< std::optional< int > >;
      TEST_ASSERT( c->execute( "SELECT $1::int[]", std::vector{ number } ).as< integers >() == integers{ 42 } );
      const std::vector< with_array > direct{ with_array{ 5 } };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", direct ).as< integers >() == integers{ 5 } );
      TEST_ASSERT( c->execute( "SELECT $1::int[]", pq::as_array( direct ) ).as< integers >() == integers{ 5 } );
      const std::vector< std::vector< with_array > > nested{ direct };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", nested ).as< std::vector< integers > >() == std::vector< integers >{ { 5 } } );

      const std::vector< std::optional< with_array > > values{ with_array{ 5 }, std::nullopt };
      const integers expected{ 5, std::nullopt };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", values ).as< integers >() == expected );
      TEST_ASSERT( c->execute( "SELECT $1::int[]", pq::as_array( values ) ).as< integers >() == expected );

      const std::vector< std::tuple< both > > wrapped{ std::tuple{ both{ 6 } } };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", wrapped ).as< integers >() == integers{ 6 } );

      c->execute( "CREATE TEMP TABLE custom_fields ( a int, b int, c int[] )" );
      const auto copy = "COPY custom_fields FROM STDIN";
      const auto insert = []( auto& writer, const auto& array ) {
         const record< with_copy > first{ with_copy{ 1 } };
         const chained second{ converted< both >{ both{ 2 } } };
         writer.insert( std::pair{ first, std::optional{ second } }, array );
      };
      pq::table_writer blocking( c->direct(), copy );
      insert( blocking, values );
      insert( blocking, pq::as_array( values ) );
      TEST_ASSERT( blocking.commit() == 2 );

      auto writer = pq::table_writer::start( c->direct(), copy );
      pq::internal::complete_attempt( writer );
      insert( writer, values );
      pq::internal::complete_attempt( writer );
      insert( writer, pq::as_array( values ) );
      pq::internal::complete_attempt( writer );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      auto count = writer.try_commit();
      while( !count ) {
         pq::internal::wait_for_interest( writer.interest(), deadline );
         count = writer.try_commit();
      }
      TEST_ASSERT( *count == 2 );
      const auto rows = c->execute( "SELECT a, b, c FROM custom_fields" );
      rows.expect_rows( 4 );
      for( const auto& row : rows ) {
         TEST_ASSERT( row.tuple< int, int, integers >() == std::tuple{ 1, 2, expected } );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
