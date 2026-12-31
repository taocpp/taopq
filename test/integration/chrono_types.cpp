// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   using namespace std::chrono;
   using namespace tao::pq;

   using instant = sys_time< microseconds >;
   using local = local_time< microseconds >;
   using clock_time = hh_mm_ss< microseconds >;

   template< typename T >
   void round_trip( connection& conn, const T& value, const oid type )
   {
      const auto r = conn.execute( "SELECT $1", value );
      TEST_ASSERT( r.type( 0 ) == type );
      TEST_ASSERT( r.template as< T >() == value );
   }

   template< typename T >
   void reject( connection& conn, const char* sql )
   {
      const auto r = conn.execute( sql );
      try {
         (void)r.as< T >();
      }
      catch( const conversion_error& ) {
         return;
      }
      TEST_FAILED;
   }

   void check_calendar( connection& conn )
   {
      round_trip( conn, 2024y / February / 29, oid::date );
      round_trip( conn, year( 0 ) / January / 1, oid::date );
      round_trip( conn, year( -4713 ) / November / 24, oid::date );
      round_trip( conn, year::max() / December / 31, oid::date );
      round_trip( conn, local( -1us ), oid::timestamp );
      round_trip( conn, local_days( year( -1 ) / May / 3 ) + 123ms, oid::timestamp );
      round_trip( conn, instant( -1us ), oid::timestamptz );
      round_trip( conn, sys_time< nanoseconds >( 234us ), oid::timestamptz );
      round_trip( conn, system_clock::time_point{}, oid::timestamptz );
      conn.execute( "SET TIME ZONE 'Asia/Kathmandu'" );
      round_trip( conn, sys_days( 2020y / March / 1 ) - 1us, oid::timestamptz );
      conn.execute( "SET TIME ZONE 'Europe/Paris'" );
      round_trip( conn, sys_days( year( 0 ) / June / 1 ) + 2us, oid::timestamptz );

      // POSIX session zones can display offsets beyond the SQL input limit.
      for( const auto* zone : { "ABC-16", "ABC+17", "ABC-100:23" } ) {
         conn.execute( "SELECT set_config('TimeZone', $1, false)", zone );
         round_trip( conn, instant{}, oid::timestamptz );
      }

      for( const auto t : { 0us, 1us, duration_cast< microseconds >( 24h ) } ) {
         const auto r = conn.execute( "SELECT $1", clock_time( t ) );
         TEST_ASSERT( r.type( 0 ) == oid::time );
         TEST_ASSERT( r.as< clock_time >().to_duration() == t );
      }

      // Use signed seconds for hh_mm_ss. Unsigned seconds work directly as an interval.
      const duration< unsigned > elapsed( 42 );
      const auto times = conn.execute( "SELECT $1, $2", hh_mm_ss( 42s ), elapsed );
      TEST_ASSERT( ( times.type( 0 ) == oid::time ) && ( times.type( 1 ) == oid::interval ) );
      TEST_ASSERT( times[ 0 ].get< hh_mm_ss< seconds > >( 0 ).to_duration() == 42s );
      TEST_ASSERT( times[ 0 ].get< duration< unsigned > >( 1 ) == elapsed );

      reject< year_month_day >( conn, "SELECT 'infinity'::date" );
      reject< local >( conn, "SELECT '-infinity'::timestamp" );
      reject< instant >( conn, "SELECT now()::timestamp" );
      reject< local >( conn, "SELECT now()" );
      reject< sys_seconds >( conn, "SELECT '2001-01-01 00:00:00.001+00'::timestamptz" );
      conn.execute( "SET DateStyle = 'SQL, DMY'" );
      reject< year_month_day >( conn, "SELECT DATE '2024-01-02'" );
      conn.execute( "SET DateStyle = 'ISO, DMY'" );
   }

   void check_intervals( connection& conn )
   {
      round_trip( conn, years( -2 ), oid::interval );
      round_trip( conn, months( 13 ), oid::interval );
      round_trip( conn, months( -14 ), oid::interval );
      round_trip( conn, months( 0 ), oid::interval );
      round_trip( conn, weeks( -3 ), oid::interval );
      round_trip( conn, days( 1 ), oid::interval );
      round_trip( conn, 48h, oid::interval );
      round_trip( conn, -31min, oid::interval );
      round_trip( conn, 1s, oid::interval );
      round_trip( conn, -250ms, oid::interval );
      round_trip( conn, -1us, oid::interval );
      round_trip( conn, 12000ns, oid::interval );
      reject< days >( conn, "SELECT interval '24 hours'" );
      reject< hours >( conn, "SELECT interval '1 day'" );
      reject< months >( conn, "SELECT interval '1 mon 1 day'" );
      reject< seconds >( conn, "SELECT interval '1 day 2 hours'" );
      reject< years >( conn, "SELECT interval '13 months'" );

      conn.execute( "SET TIME ZONE 'America/New_York'" );
      const instant before = sys_days( 2024y / March / 9 ) + 17h;
      TEST_ASSERT( conn.execute( "SELECT $1 + $2", before, days( 1 ) ).as< instant >() == ( before + 23h ) );
      TEST_ASSERT( conn.execute( "SELECT $1 + $2", before, 24h ).as< instant >() == ( before + 24h ) );
   }

   void check_bindings( connection& conn )
   {
      const auto id = conn.prepare( "chrono", "SELECT $1::date, $2::time, $3::timestamp, $4::timestamptz, $5::interval" );
      const auto date = 2024y / February / 29;
      const auto params = parameter( date, clock_time( 1us ), local( 2us ), instant( 3us ), months( 4 ) );
      const auto r = conn.execute( id, params );
      TEST_ASSERT( r[ 0 ].get< year_month_day >( 0 ) == date );
      TEST_ASSERT( r[ 0 ].get< clock_time >( 1 ).to_duration() == 1us );
      TEST_ASSERT( r[ 0 ].get< local >( 2 ) == local( 2us ) );
      TEST_ASSERT( r[ 0 ].get< instant >( 3 ) == instant( 3us ) );
      TEST_ASSERT( r[ 0 ].get< months >( 4 ) == months( 4 ) );

      using nullable = std::optional< year_month_day >;
      TEST_ASSERT( !conn.execute( "SELECT $1", nullable{} ).as< nullable >() );
      const std::vector< nullable > dates{ date, std::nullopt, year( 0 ) / March / 1 };
      const std::vector< instant > timestamps{ instant( -1us ), instant( 0us ) };
      const auto arrays = conn.execute( "SELECT $1, $2", dates, timestamps );
      TEST_ASSERT( arrays.type( 0 ) == oid::date_array );
      TEST_ASSERT( arrays.type( 1 ) == oid::timestamptz_array );
      TEST_ASSERT( arrays[ 0 ].get< std::vector< nullable > >( 0 ) == dates );
      TEST_ASSERT( arrays[ 0 ].get< std::vector< instant > >( 1 ) == timestamps );

      const auto tr = conn.transaction();
      tr->execute( "CREATE TEMP TABLE chrono_copy (d date, t time, l timestamp, i timestamptz, span interval)" );
      table_writer writer( tr, "COPY chrono_copy FROM STDIN" );
      writer.insert( date, clock_time( 24h ), local( -1us ), instant( 42us ), days( 3 ) );
      TEST_ASSERT( writer.commit() == 1 );
      table_reader reader( tr, "COPY chrono_copy TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      const auto [ d, t, l, i, span ] = reader.row().as< std::tuple< year_month_day, clock_time, local, instant, days > >();
      TEST_ASSERT( ( d == date ) && ( t.to_duration() == 24h ) && ( l == local( -1us ) ) && ( i == instant( 42us ) ) && ( span == days( 3 ) ) );
      TEST_ASSERT( !reader.get_row() );
      tr->commit();
   }

   void check_timestamp_array( connection& conn )
   {
      using timestamps = std::vector< std::optional< instant > >;
      const timestamps expected{ instant( -1us ), std::nullopt, instant( 42us ) };
      auto source = expected;
      const parameter snapshot( source );
      source.clear();

      const auto tr = conn.transaction();
      const auto result = tr->execute( "SELECT $1", snapshot );
      TEST_ASSERT( result.type( 0 ) == oid::timestamptz_array );
      TEST_ASSERT( result.as< timestamps >() == expected );

      tr->execute( "CREATE TEMP TABLE timestamp_arrays (samples timestamptz[])" );
      table_writer writer( tr, "COPY timestamp_arrays FROM STDIN" );
      try {
         using precise = sys_time< nanoseconds >;
         writer.insert( std::vector< precise >{ precise( 1us ), precise( 1ns ) } );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
         TEST_ASSERT( writer.columns() == 1 );
      }
      writer.insert( expected );
      TEST_ASSERT( writer.commit() == 1 );
      TEST_ASSERT( tr->execute( "SELECT samples FROM timestamp_arrays" ).as< timestamps >() == expected );
      tr->commit();
   }

   void run()
   {
      const auto conn = connection::create( internal::test_database() );
      conn->execute( "SET DateStyle = 'ISO, MDY'" );
      conn->execute( "SET IntervalStyle = 'postgres'" );
      check_calendar( *conn );
      check_intervals( *conn );
      check_bindings( *conn );
      check_timestamp_array( *conn );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
