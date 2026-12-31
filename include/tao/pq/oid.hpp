// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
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

   namespace internal
   {
      struct builtin_type_info
      {
         std::string_view name;
         oid array_type = oid::invalid;
         oid element_type = oid::invalid;
      };

      [[nodiscard]] constexpr auto lookup_builtin_type( const oid type ) noexcept -> builtin_type_info
      {
         // Keep the switch exhaustive so new enumerators trigger a compiler warning.
         switch( type ) {
            case oid::invalid:
               return {};

            case oid::boolean:
               return { "bool", oid::boolean_array };
            case oid::boolean_array:
               return { "_bool", oid::invalid, oid::boolean };

            case oid::bytea:
               return { "bytea", oid::bytea_array };
            case oid::bytea_array:
               return { "_bytea", oid::invalid, oid::bytea };

            case oid::name:
               return { "name", oid::name_array };
            case oid::name_array:
               return { "_name", oid::invalid, oid::name };

            case oid::int8:
               return { "int8", oid::int8_array };
            case oid::int8_array:
               return { "_int8", oid::invalid, oid::int8 };

            case oid::int2:
               return { "int2", oid::int2_array };
            case oid::int2_array:
               return { "_int2", oid::invalid, oid::int2 };

            case oid::int4:
               return { "int4", oid::int4_array };
            case oid::int4_array:
               return { "_int4", oid::invalid, oid::int4 };

            case oid::text:
               return { "text", oid::text_array };
            case oid::text_array:
               return { "_text", oid::invalid, oid::text };

            case oid::oid:
               return { "oid", oid::oid_array };
            case oid::oid_array:
               return { "_oid", oid::invalid, oid::oid };

            case oid::json:
               return { "json", oid::json_array };
            case oid::json_array:
               return { "_json", oid::invalid, oid::json };

            case oid::xml:
               return { "xml", oid::xml_array };
            case oid::xml_array:
               return { "_xml", oid::invalid, oid::xml };

            case oid::cidr:
               return { "cidr", oid::cidr_array };
            case oid::cidr_array:
               return { "_cidr", oid::invalid, oid::cidr };

            case oid::float4:
               return { "float4", oid::float4_array };
            case oid::float4_array:
               return { "_float4", oid::invalid, oid::float4 };

            case oid::float8:
               return { "float8", oid::float8_array };
            case oid::float8_array:
               return { "_float8", oid::invalid, oid::float8 };

            case oid::macaddr8:
               return { "macaddr8", oid::macaddr8_array };
            case oid::macaddr8_array:
               return { "_macaddr8", oid::invalid, oid::macaddr8 };

            case oid::money:
               return { "money", oid::money_array };
            case oid::money_array:
               return { "_money", oid::invalid, oid::money };

            case oid::macaddr:
               return { "macaddr", oid::macaddr_array };
            case oid::macaddr_array:
               return { "_macaddr", oid::invalid, oid::macaddr };

            case oid::inet:
               return { "inet", oid::inet_array };
            case oid::inet_array:
               return { "_inet", oid::invalid, oid::inet };

            case oid::bpchar:
               return { "bpchar", oid::bpchar_array };
            case oid::bpchar_array:
               return { "_bpchar", oid::invalid, oid::bpchar };

            case oid::varchar:
               return { "varchar", oid::varchar_array };
            case oid::varchar_array:
               return { "_varchar", oid::invalid, oid::varchar };

            case oid::date:
               return { "date", oid::date_array };
            case oid::date_array:
               return { "_date", oid::invalid, oid::date };

            case oid::time:
               return { "time", oid::time_array };
            case oid::time_array:
               return { "_time", oid::invalid, oid::time };

            case oid::timestamp:
               return { "timestamp", oid::timestamp_array };
            case oid::timestamp_array:
               return { "_timestamp", oid::invalid, oid::timestamp };

            case oid::timestamptz:
               return { "timestamptz", oid::timestamptz_array };
            case oid::timestamptz_array:
               return { "_timestamptz", oid::invalid, oid::timestamptz };

            case oid::interval:
               return { "interval", oid::interval_array };
            case oid::interval_array:
               return { "_interval", oid::invalid, oid::interval };

            case oid::timetz:
               return { "timetz", oid::timetz_array };
            case oid::timetz_array:
               return { "_timetz", oid::invalid, oid::timetz };

            case oid::bit:
               return { "bit", oid::bit_array };
            case oid::bit_array:
               return { "_bit", oid::invalid, oid::bit };

            case oid::varbit:
               return { "varbit", oid::varbit_array };
            case oid::varbit_array:
               return { "_varbit", oid::invalid, oid::varbit };

            case oid::numeric:
               return { "numeric", oid::numeric_array };
            case oid::numeric_array:
               return { "_numeric", oid::invalid, oid::numeric };

            case oid::uuid:
               return { "uuid", oid::uuid_array };
            case oid::uuid_array:
               return { "_uuid", oid::invalid, oid::uuid };

            case oid::tsvector:
               return { "tsvector", oid::tsvector_array };
            case oid::tsvector_array:
               return { "_tsvector", oid::invalid, oid::tsvector };

            case oid::tsquery:
               return { "tsquery", oid::tsquery_array };
            case oid::tsquery_array:
               return { "_tsquery", oid::invalid, oid::tsquery };

            case oid::jsonb:
               return { "jsonb", oid::jsonb_array };
            case oid::jsonb_array:
               return { "_jsonb", oid::invalid, oid::jsonb };

            case oid::int4range:
               return { "int4range", oid::int4range_array };
            case oid::int4range_array:
               return { "_int4range", oid::invalid, oid::int4range };

            case oid::numrange:
               return { "numrange", oid::numrange_array };
            case oid::numrange_array:
               return { "_numrange", oid::invalid, oid::numrange };

            case oid::tsrange:
               return { "tsrange", oid::tsrange_array };
            case oid::tsrange_array:
               return { "_tsrange", oid::invalid, oid::tsrange };

            case oid::tstzrange:
               return { "tstzrange", oid::tstzrange_array };
            case oid::tstzrange_array:
               return { "_tstzrange", oid::invalid, oid::tstzrange };

            case oid::daterange:
               return { "daterange", oid::daterange_array };
            case oid::daterange_array:
               return { "_daterange", oid::invalid, oid::daterange };

            case oid::int8range:
               return { "int8range", oid::int8range_array };
            case oid::int8range_array:
               return { "_int8range", oid::invalid, oid::int8range };

            case oid::int4multirange:
               return { "int4multirange", oid::int4multirange_array };
            case oid::int4multirange_array:
               return { "_int4multirange", oid::invalid, oid::int4multirange };

            case oid::nummultirange:
               return { "nummultirange", oid::nummultirange_array };
            case oid::nummultirange_array:
               return { "_nummultirange", oid::invalid, oid::nummultirange };

            case oid::tsmultirange:
               return { "tsmultirange", oid::tsmultirange_array };
            case oid::tsmultirange_array:
               return { "_tsmultirange", oid::invalid, oid::tsmultirange };

            case oid::tstzmultirange:
               return { "tstzmultirange", oid::tstzmultirange_array };
            case oid::tstzmultirange_array:
               return { "_tstzmultirange", oid::invalid, oid::tstzmultirange };

            case oid::datemultirange:
               return { "datemultirange", oid::datemultirange_array };
            case oid::datemultirange_array:
               return { "_datemultirange", oid::invalid, oid::datemultirange };

            case oid::int8multirange:
               return { "int8multirange", oid::int8multirange_array };
            case oid::int8multirange_array:
               return { "_int8multirange", oid::invalid, oid::int8multirange };
         }
         return {};  // Unnamed OID.
      }

   }  // namespace internal

   [[nodiscard]] constexpr auto builtin_type_name( const oid type ) noexcept -> std::string_view
   {
      return internal::lookup_builtin_type( type ).name;
   }

   [[nodiscard]] constexpr auto builtin_array_type( const oid type ) noexcept -> oid
   {
      return internal::lookup_builtin_type( type ).array_type;
   }

   [[nodiscard]] constexpr auto builtin_element_type( const oid type ) noexcept -> oid
   {
      return internal::lookup_builtin_type( type ).element_type;
   }

   [[nodiscard]] constexpr auto taopq_format_as( const oid value ) noexcept -> Oid
   {
      return std::to_underlying( value );
   }

}  // namespace tao::pq

#endif
