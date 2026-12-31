// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <ios>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace example
{
   struct type_info
   {
      tao::pq::oid id;
      tao::pq::oid array_id;
   };
}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::type_info > = true;

namespace
{
   using tao::pq::oid;

   static_assert( std::to_underlying( oid::invalid ) == InvalidOid );
   constexpr auto unnamed = static_cast< oid >( 123456 );
   constexpr auto maximum = static_cast< oid >( 4294967295U );

   void check_conversions( tao::pq::connection& c )
   {
      for( const auto id : { oid::invalid, oid::int4, oid::oid, unnamed, maximum } ) {
         const auto r = c.execute( "SELECT $1, pg_typeof($1)::text", id );
         TEST_ASSERT( r.type( 0 ) == oid::oid );
         TEST_ASSERT( r[ 0 ][ 0 ].as< oid >() == id );
         TEST_ASSERT( r[ 0 ][ 1 ].as< std::string >() == "oid" );
      }
      TEST_ASSERT( c.execute( "SELECT 23" ).as< oid >() == oid::int4 );
      TEST_ASSERT( c.execute( "SELECT '00023'::text" ).as< oid >() == oid::int4 );
      TEST_ASSERT( c.execute( "SELECT 'pg_catalog.pg_class'::regclass::oid" ).as< oid >() != oid::invalid );
      const auto missing = c.execute( "SELECT $1", std::optional< oid >{} );
      TEST_ASSERT( missing.type( 0 ) == oid::oid );
      TEST_ASSERT( !missing.as< std::optional< oid > >() );
      try {
         std::ignore = missing.as< oid >();
         TEST_FAILED;
      }
      catch( const tao::pq::conversion_error& ) {
         TEST_ASSERT( missing[ 0 ][ 0 ].is_null() );
      }

      const auto prepared = c.prepare( "lookup_type", "SELECT oid, typarray FROM pg_catalog.pg_type WHERE oid = $1::oid" );
      const auto info = c.execute( prepared, oid::int4 ).as< example::type_info >();
      TEST_ASSERT( ( info.id == oid::int4 ) && ( info.array_id == oid::int4_array ) );
      const auto r = c.execute( "SELECT $1, $2", info );
      TEST_ASSERT( r.as< std::pair< oid, oid > >() == std::pair{ info.id, info.array_id } );
      TEST_ASSERT( r.iter< std::tuple< oid, oid > >().front() == std::tuple{ info.id, info.array_id } );

      tao::pq::parameter params;
      params.bind( unnamed, maximum );
      const auto dynamic = c.execute( "SELECT $1, $2", params );
      TEST_ASSERT( ( dynamic.type( 0 ) == oid::oid ) && ( dynamic.type( 1 ) == oid::oid ) );
      TEST_ASSERT( dynamic.as< std::tuple< oid, oid > >() == std::tuple{ unnamed, maximum } );

      using ids = std::vector< std::optional< oid > >;
      const ids values{ oid::invalid, std::nullopt, oid::uuid, unnamed, maximum };
      const auto arrays = c.execute( "SELECT $1, pg_typeof($1)::text, $2, $3, $4", values, ids{}, ids{ std::nullopt }, std::optional< ids >{} );
      for( const auto index : { 0U, 2U, 3U, 4U } ) {
         TEST_ASSERT( arrays.type( index ) == oid::oid_array );
      }
      TEST_ASSERT( arrays[ 0 ].get< ids >( 0 ) == values );
      TEST_ASSERT( arrays[ 0 ].get< std::string >( 1 ) == "oid[]" );
      TEST_ASSERT( arrays[ 0 ].get< ids >( 2 ).empty() );
      TEST_ASSERT( arrays[ 0 ].get< ids >( 3 ) == ids{ std::nullopt } );
      TEST_ASSERT( arrays[ 0 ][ 4 ].is_null() );

      const std::vector< ids > matrix{ { oid::int4, std::nullopt }, { unnamed, maximum } };
      const auto nested = c.execute( "SELECT $1", tao::pq::parameter( matrix ) );
      TEST_ASSERT( nested.type( 0 ) == oid::oid_array );
      TEST_ASSERT( nested.as< std::vector< ids > >() == matrix );

      const auto as_integers = c.prepare( "as_integers", "SELECT $1::bigint[]" );
      const auto converted = c.execute( as_integers, values );
      TEST_ASSERT( converted.type( 0 ) == oid::int8_array );
      TEST_ASSERT( converted.as< ids >() == values );
   }

   void check_composite_parameters( tao::pq::connection& c )
   {
      static_assert( tao::pq::parameter_traits< example::type_info >::type< 1 >() == oid::oid );
      c.execute( "SET DateStyle = 'ISO, MDY'" );
      using record = std::pair< oid, std::tuple< tao::pq::binary, std::chrono::year_month_day > >;
      std::optional< record > value;
      const auto check = [ & ]( const auto& argument ) {
         const auto rows = c.execute( "SELECT $1, $2, $3", argument );
         TEST_ASSERT( ( rows.type( 0 ) == oid::oid ) && ( rows.type( 1 ) == oid::bytea ) && ( rows.type( 2 ) == oid::date ) );
         TEST_ASSERT( rows.template as< std::optional< record > >() == value );
      };
      check( value );
      check( tao::pq::parameter( value ) );
      value.emplace( oid::int4, std::tuple{ tao::pq::binary{}, std::chrono::year( 2024 ) / 2 / 29 } );
      check( value );
      check( tao::pq::parameter( value ) );

      using ids = std::vector< std::optional< std::tuple< oid > > >;
      const ids values{ std::tuple{ oid::int4 }, std::nullopt };
      const auto arrays = c.execute( "SELECT $1, $2, $3", values, ids{}, ids{ std::nullopt } );
      for( const auto i : { 0U, 1U, 2U } ) {
         TEST_ASSERT( arrays.type( i ) == oid::oid_array );
      }
      TEST_ASSERT( arrays[ 0 ].get< ids >( 0 ) == values );
      TEST_ASSERT( arrays[ 0 ].get< ids >( 1 ).empty() );
      TEST_ASSERT( arrays[ 0 ].get< ids >( 2 ) == ids{ std::nullopt } );
      const auto prepared = c.prepare( "wrapped_ids", "SELECT $1::bigint[]" );
      const auto converted = c.execute( prepared, values );
      TEST_ASSERT( ( converted.type( 0 ) == oid::int8_array ) && ( converted.as< ids >() == values ) );
   }

   void check_copy( tao::pq::connection& c )
   {
      const auto tr = c.transaction();
      tr->execute( "CREATE TEMP TABLE oid_values (position integer, id oid)" );
      const std::vector< std::optional< oid > > ids{ std::nullopt, oid::invalid, oid::int4, unnamed, maximum };
      tao::pq::table_writer writer( tr, "COPY oid_values FROM STDIN" );
      int position = 0;
      for( const auto id : ids ) {
         writer.insert( position++, id );
      }
      TEST_ASSERT( writer.commit() == ids.size() );
      tao::pq::table_reader reader( tr, "COPY (SELECT id FROM oid_values ORDER BY position) TO STDOUT" );
      TEST_ASSERT( reader.as_container< std::vector< std::optional< oid > > >() == ids );
   }

   void check_large_object( tao::pq::connection& c )
   {
      const auto tr = c.transaction();
      tr->execute( "CREATE TEMP TABLE documents (content oid)" );
      const auto id = tao::pq::large_object::create( tr );
      {
         tao::pq::large_object output( tr, id, std::ios::out );
         output.write( "payload" );
      }
      tr->execute( "INSERT INTO documents VALUES ($1)", id );
      const auto stored = tr->execute( "SELECT content FROM documents" ).as< oid >();
      TEST_ASSERT( stored == id );
      tao::pq::large_object input( tr, stored, std::ios::in );
      TEST_ASSERT( input.read< std::string >( 10 ) == "payload" );
   }

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::test_database() );
      check_conversions( *connection );
      check_composite_parameters( *connection );
      check_copy( *connection );
      check_large_object( *connection );
      const auto version = connection->server_version();
      using type_info = std::tuple< Oid, Oid, std::string, Oid >;
      const auto catalog = connection->execute( "SELECT t.typname, t.oid, a.oid, a.typname, a.typelem FROM pg_catalog.pg_type t "
                                                "JOIN pg_catalog.pg_type a ON a.oid = t.typarray "
                                                "JOIN pg_catalog.pg_namespace n ON n.oid = t.typnamespace "
                                                "WHERE n.nspname = 'pg_catalog'" )
                              .as_container< std::map< std::string, type_info > >();

      const auto check = [ & ]( const std::string& name, const oid type, const oid array ) {
         const auto& [ type_id, array_id, array_name, element_id ] = catalog.at( name );
         TEST_ASSERT( type_id == std::to_underlying( type ) );
         TEST_ASSERT( array_id == std::to_underlying( array ) );
         TEST_ASSERT( element_id == std::to_underlying( type ) );
         TEST_ASSERT( tao::pq::builtin_type_name( type ) == name );
         TEST_ASSERT( tao::pq::builtin_type_name( array ) == array_name );
         TEST_ASSERT( tao::pq::builtin_array_type( type ) == array );
         TEST_ASSERT( tao::pq::builtin_element_type( array ) == type );
         TEST_ASSERT( tao::pq::builtin_array_type( array ) == oid::invalid );
         TEST_ASSERT( tao::pq::builtin_element_type( type ) == oid::invalid );
      };

      check( "bool", oid::boolean, oid::boolean_array );
      check( "bytea", oid::bytea, oid::bytea_array );
      check( "name", oid::name, oid::name_array );
      check( "int8", oid::int8, oid::int8_array );
      check( "int2", oid::int2, oid::int2_array );
      check( "int4", oid::int4, oid::int4_array );
      check( "text", oid::text, oid::text_array );
      check( "oid", oid::oid, oid::oid_array );
      check( "xml", oid::xml, oid::xml_array );
      check( "cidr", oid::cidr, oid::cidr_array );
      check( "float4", oid::float4, oid::float4_array );
      check( "float8", oid::float8, oid::float8_array );
      check( "money", oid::money, oid::money_array );
      check( "macaddr", oid::macaddr, oid::macaddr_array );
      check( "inet", oid::inet, oid::inet_array );
      check( "bpchar", oid::bpchar, oid::bpchar_array );
      check( "varchar", oid::varchar, oid::varchar_array );
      check( "date", oid::date, oid::date_array );
      check( "time", oid::time, oid::time_array );
      check( "timestamp", oid::timestamp, oid::timestamp_array );
      check( "timestamptz", oid::timestamptz, oid::timestamptz_array );
      check( "interval", oid::interval, oid::interval_array );
      check( "timetz", oid::timetz, oid::timetz_array );
      check( "bit", oid::bit, oid::bit_array );
      check( "varbit", oid::varbit, oid::varbit_array );
      check( "numeric", oid::numeric, oid::numeric_array );
      check( "uuid", oid::uuid, oid::uuid_array );
      check( "tsvector", oid::tsvector, oid::tsvector_array );
      check( "tsquery", oid::tsquery, oid::tsquery_array );
      if( version >= 90200 ) {
         check( "json", oid::json, oid::json_array );
         check( "int4range", oid::int4range, oid::int4range_array );
         check( "numrange", oid::numrange, oid::numrange_array );
         check( "tsrange", oid::tsrange, oid::tsrange_array );
         check( "tstzrange", oid::tstzrange, oid::tstzrange_array );
         check( "daterange", oid::daterange, oid::daterange_array );
         check( "int8range", oid::int8range, oid::int8range_array );
      }
      if( version >= 90400 ) {
         check( "jsonb", oid::jsonb, oid::jsonb_array );
      }
      if( version >= 100000 ) {
         check( "macaddr8", oid::macaddr8, oid::macaddr8_array );
      }
      if( version >= 140000 ) {
         check( "int4multirange", oid::int4multirange, oid::int4multirange_array );
         check( "nummultirange", oid::nummultirange, oid::nummultirange_array );
         check( "tsmultirange", oid::tsmultirange, oid::tsmultirange_array );
         check( "tstzmultirange", oid::tstzmultirange, oid::tstzmultirange_array );
         check( "datemultirange", oid::datemultirange, oid::datemultirange_array );
         check( "int8multirange", oid::int8multirange, oid::int8multirange_array );
      }

      const auto result = connection->execute( "SELECT NULL::boolean, 1::integer, ARRAY[[1,2],[3,4]], NULL::oid" );
      TEST_ASSERT( result.type( 0 ) == oid::boolean );
      TEST_ASSERT( result.type( 1 ) == oid::int4 );
      TEST_ASSERT( result.type( 2 ) == oid::int4_array );
      TEST_ASSERT( tao::pq::builtin_element_type( result.type( 2 ) ) == oid::int4 );
      TEST_ASSERT( result.type( 3 ) == oid::oid );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
