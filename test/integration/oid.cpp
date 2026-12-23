// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <string>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using tao::pq::oid;

   static_assert( std::to_underlying( oid::invalid ) == InvalidOid );

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" ) );
      const auto version = PQserverVersion( connection->underlying_raw_ptr() );
      const auto catalog = connection->execute( "SELECT t.typname, t.oid, t.typarray FROM pg_catalog.pg_type t "
                                                "JOIN pg_catalog.pg_namespace n ON n.oid = t.typnamespace "
                                                "WHERE n.nspname = 'pg_catalog' AND t.typarray <> 0" )
                              .map< std::string, std::pair< Oid, Oid > >();

      const auto check = [ & ]( const std::string& name, const oid type, const oid array ) {
         const auto& [ type_id, array_id ] = catalog.at( name );
         TEST_ASSERT( type_id == std::to_underlying( type ) );
         TEST_ASSERT( array_id == std::to_underlying( array ) );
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
      TEST_ASSERT( result.type( 3 ) == oid::oid );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
