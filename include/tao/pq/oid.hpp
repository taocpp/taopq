// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_OID_HPP
#define TAO_PQ_OID_HPP

#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/internal/format_as.hpp>

namespace tao::pq
{
   static_assert( InvalidOid == 0 );

   enum class oid : Oid
   {
      invalid = 0,

      // Selected built-in PostgreSQL types and their arrays (pg_type.oid and typarray).
      boolean = 16,
      bytea = 17,
      name = 19,
      int8 = 20,
      int2 = 21,
      int4 = 23,
      text = 25,
      oid = 26,
      json = 114,
      xml = 142,
      xml_array = 143,
      json_array = 199,
      cidr = 650,
      cidr_array = 651,
      float4 = 700,
      float8 = 701,
      macaddr8 = 774,
      macaddr8_array = 775,
      money = 790,
      money_array = 791,
      macaddr = 829,
      inet = 869,
      boolean_array = 1000,
      bytea_array = 1001,
      name_array = 1003,
      int2_array = 1005,
      int4_array = 1007,
      text_array = 1009,
      bpchar_array = 1014,
      varchar_array = 1015,
      int8_array = 1016,
      float4_array = 1021,
      float8_array = 1022,
      oid_array = 1028,
      macaddr_array = 1040,
      inet_array = 1041,
      bpchar = 1042,
      varchar = 1043,
      date = 1082,
      time = 1083,
      timestamp = 1114,
      timestamp_array = 1115,
      date_array = 1182,
      time_array = 1183,
      timestamptz = 1184,
      timestamptz_array = 1185,
      interval = 1186,
      interval_array = 1187,
      numeric_array = 1231,
      timetz = 1266,
      timetz_array = 1270,
      bit = 1560,
      bit_array = 1561,
      varbit = 1562,
      varbit_array = 1563,
      numeric = 1700,
      uuid = 2950,
      uuid_array = 2951,
      tsvector = 3614,
      tsquery = 3615,
      tsvector_array = 3643,
      tsquery_array = 3645,
      jsonb = 3802,
      jsonb_array = 3807,
      int4range = 3904,
      int4range_array = 3905,
      numrange = 3906,
      numrange_array = 3907,
      tsrange = 3908,
      tsrange_array = 3909,
      tstzrange = 3910,
      tstzrange_array = 3911,
      daterange = 3912,
      daterange_array = 3913,
      int8range = 3926,
      int8range_array = 3927,
      int4multirange = 4451,
      nummultirange = 4532,
      tsmultirange = 4533,
      tstzmultirange = 4534,
      datemultirange = 4535,
      int8multirange = 4536,
      int4multirange_array = 6150,
      nummultirange_array = 6151,
      tsmultirange_array = 6152,
      tstzmultirange_array = 6153,
      datemultirange_array = 6155,
      int8multirange_array = 6157
   };

   [[nodiscard]] constexpr auto builtin_type_name( const oid type ) noexcept -> std::string_view
   {
      // Keep the switch exhaustive so new enumerators trigger a compiler warning.
      switch( type ) {
         case oid::invalid:
            return {};

         case oid::boolean:
            return "bool";

         case oid::bytea:
            return "bytea";

         case oid::name:
            return "name";

         case oid::int8:
            return "int8";

         case oid::int2:
            return "int2";

         case oid::int4:
            return "int4";

         case oid::text:
            return "text";

         case oid::oid:
            return "oid";

         case oid::json:
            return "json";

         case oid::xml:
            return "xml";

         case oid::xml_array:
            return "_xml";

         case oid::json_array:
            return "_json";

         case oid::cidr:
            return "cidr";

         case oid::cidr_array:
            return "_cidr";

         case oid::float4:
            return "float4";

         case oid::float8:
            return "float8";

         case oid::macaddr8:
            return "macaddr8";

         case oid::macaddr8_array:
            return "_macaddr8";

         case oid::money:
            return "money";

         case oid::money_array:
            return "_money";

         case oid::macaddr:
            return "macaddr";

         case oid::inet:
            return "inet";

         case oid::boolean_array:
            return "_bool";

         case oid::bytea_array:
            return "_bytea";

         case oid::name_array:
            return "_name";

         case oid::int2_array:
            return "_int2";

         case oid::int4_array:
            return "_int4";

         case oid::text_array:
            return "_text";

         case oid::bpchar_array:
            return "_bpchar";

         case oid::varchar_array:
            return "_varchar";

         case oid::int8_array:
            return "_int8";

         case oid::float4_array:
            return "_float4";

         case oid::float8_array:
            return "_float8";

         case oid::oid_array:
            return "_oid";

         case oid::macaddr_array:
            return "_macaddr";

         case oid::inet_array:
            return "_inet";

         case oid::bpchar:
            return "bpchar";

         case oid::varchar:
            return "varchar";

         case oid::date:
            return "date";

         case oid::time:
            return "time";

         case oid::timestamp:
            return "timestamp";

         case oid::timestamp_array:
            return "_timestamp";

         case oid::date_array:
            return "_date";

         case oid::time_array:
            return "_time";

         case oid::timestamptz:
            return "timestamptz";

         case oid::timestamptz_array:
            return "_timestamptz";

         case oid::interval:
            return "interval";

         case oid::interval_array:
            return "_interval";

         case oid::numeric_array:
            return "_numeric";

         case oid::timetz:
            return "timetz";

         case oid::timetz_array:
            return "_timetz";

         case oid::bit:
            return "bit";

         case oid::bit_array:
            return "_bit";

         case oid::varbit:
            return "varbit";

         case oid::varbit_array:
            return "_varbit";

         case oid::numeric:
            return "numeric";

         case oid::uuid:
            return "uuid";

         case oid::uuid_array:
            return "_uuid";

         case oid::tsvector:
            return "tsvector";

         case oid::tsquery:
            return "tsquery";

         case oid::tsvector_array:
            return "_tsvector";

         case oid::tsquery_array:
            return "_tsquery";

         case oid::jsonb:
            return "jsonb";

         case oid::jsonb_array:
            return "_jsonb";

         case oid::int4range:
            return "int4range";

         case oid::int4range_array:
            return "_int4range";

         case oid::numrange:
            return "numrange";

         case oid::numrange_array:
            return "_numrange";

         case oid::tsrange:
            return "tsrange";

         case oid::tsrange_array:
            return "_tsrange";

         case oid::tstzrange:
            return "tstzrange";

         case oid::tstzrange_array:
            return "_tstzrange";

         case oid::daterange:
            return "daterange";

         case oid::daterange_array:
            return "_daterange";

         case oid::int8range:
            return "int8range";

         case oid::int8range_array:
            return "_int8range";

         case oid::int4multirange:
            return "int4multirange";

         case oid::nummultirange:
            return "nummultirange";

         case oid::tsmultirange:
            return "tsmultirange";

         case oid::tstzmultirange:
            return "tstzmultirange";

         case oid::datemultirange:
            return "datemultirange";

         case oid::int8multirange:
            return "int8multirange";

         case oid::int4multirange_array:
            return "_int4multirange";

         case oid::nummultirange_array:
            return "_nummultirange";

         case oid::tsmultirange_array:
            return "_tsmultirange";

         case oid::tstzmultirange_array:
            return "_tstzmultirange";

         case oid::datemultirange_array:
            return "_datemultirange";

         case oid::int8multirange_array:
            return "_int8multirange";
      }
      return {};  // Unnamed OID.
   }

   [[nodiscard]] constexpr auto taopq_format_as( const oid value ) noexcept -> Oid
   {
      return std::to_underlying( value );
   }

}  // namespace tao::pq

#endif
