// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/chrono.hpp>

#include "utils/parameter_traits.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <ratio>
#include <source_location>
#include <string>
#include <string_view>

namespace
{
   using namespace std::chrono;
   using namespace tao::pq::test;
   using tao::pq::oid;

   template< oid Type, typename T >
   void check_chrono( const T& input, const std::string_view text, const std::source_location location = std::source_location::current() )
   {
      static_assert( check_scalar_arguments< T >() );
      // Chrono text needs quotes in an array and no escaping in COPY.
      check_encoding( input, std::array{ plain_text_column( text, Type ) }, '"' + std::string( text ) + '"', location );
      check_owned_text< Type >( input, text );
   }

   static_assert( check_argument< steady_clock::time_point, calls{} >() );
   static_assert( check_argument< duration< double >, calls{} >() );
   static_assert( check_argument< sys_time< duration< double > >, calls{} >() );
   static_assert( check_argument< hh_mm_ss< duration< double > >, calls{} >() );

   constexpr auto first = year( -4713 ) / November / 24;
   constexpr auto last = year::max() / December / 31;

   void check_dates()
   {
      check_chrono< oid::date >( first, "4714-11-24 BC" );
      check_chrono< oid::date >( year( 0 ) / January / 1, "0001-01-01 BC" );
      check_chrono< oid::date >( 2024y / February / 29, "2024-02-29" );
      check_chrono< oid::date >( last, "32767-12-31" );
      check_invalid_text( 2023y / February / 29 );
      check_invalid_text( year( -4713 ) / November / 23 );
   }

   void check_timestamps()
   {
      using instant = sys_time< microseconds >;
      using local = local_time< microseconds >;
      check_chrono< oid::timestamptz >( system_clock::time_point{}, "1970-01-01 00:00:00.000000+00" );
      check_chrono< oid::timestamptz >( instant( -1us ), "1969-12-31 23:59:59.999999+00" );
      check_chrono< oid::timestamp >( local( -1us ), "1969-12-31 23:59:59.999999" );
      check_chrono< oid::timestamptz >( sys_time< nanoseconds >( 1000ns ), "1970-01-01 00:00:00.000001+00" );
      check_invalid_text( sys_time< nanoseconds >( -1ns ) );
      check_invalid_text( local_time< nanoseconds >( 1001ns ) );

      // Day precision still denotes a timestamp. The UTC offset precedes the era.
      check_chrono< oid::timestamptz >( sys_days( first ), "4714-11-24 00:00:00.000000+00 BC" );
      check_chrono< oid::timestamp >( local_days( first ), "4714-11-24 00:00:00.000000 BC" );
      check_chrono< oid::timestamp >( local_days( last ) + 24h - 1us, "32767-12-31 23:59:59.999999" );
      check_invalid_text( sys_days( first ) - 1us );
      check_invalid_text( local_days( last ) + days( 1 ) );
      check_invalid_text( sys_seconds::max() );
      check_invalid_text( instant::min() );
      check_invalid_text( instant::max() );
   }

   void check_time_of_day()
   {
      using clock_time = hh_mm_ss< microseconds >;
      check_chrono< oid::time >( clock_time( 0us ), "00:00:00.000000" );
      check_chrono< oid::time >( clock_time( 1us ), "00:00:00.000001" );
      check_chrono< oid::time >( hh_mm_ss( 12h + 34min + 56s + 123ms ), "12:34:56.123000" );
      check_chrono< oid::time >( hh_mm_ss( 1000ns ), "00:00:00.000001" );
      check_chrono< oid::time >( clock_time( 24h ), "24:00:00.000000" );
      check_invalid_text( clock_time( -1us ) );
      check_invalid_text( clock_time( 24h + 1us ) );
      check_invalid_text( hh_mm_ss( 25h ) );
      check_invalid_text( hh_mm_ss( 1ns ) );
   }

   void check_intervals()
   {
      check_chrono< oid::interval >( years( -2 ), "-24 months" );
      check_chrono< oid::interval >( months( 13 ), "13 months" );
      check_chrono< oid::interval >( weeks( -3 ), "-21 days" );
      check_chrono< oid::interval >( days( 1 ), "1 days" );
      check_chrono< oid::interval >( 24h, "86400000000 microseconds" );
      check_chrono< oid::interval >( -31min, "-1860000000 microseconds" );
      check_chrono< oid::interval >( 1s, "1000000 microseconds" );
      check_chrono< oid::interval >( 1ms, "1000 microseconds" );
      check_chrono< oid::interval >( 0us, "0 microseconds" );
      check_chrono< oid::interval >( -1000ns, "-1 microseconds" );
      check_invalid_text( 999ns );
      check_invalid_text( weeks::max() );
      check_invalid_text( years::min() );
      // The representation of std::chrono::hours can be only 32 bits.
      using wide_hours = duration< std::int64_t, hours::period >;
      check_invalid_text( wide_hours::max() );
   }

   void check_custom_durations()
   {
      // Integral thirds can represent whole seconds, but hh_mm_ss cannot
      // represent their individual ticks with decimal subseconds.
      using thirds = duration< int, std::ratio< 1, 3 > >;
      static_assert( check_argument< hh_mm_ss< thirds >, calls{} >() );
      check_chrono< oid::interval >( thirds( 3 ), "1000000 microseconds" );
      check_invalid_text( thirds( 1 ) );

      constexpr auto limit = std::numeric_limits< std::intmax_t >::max() / 1000000;
      static_assert( check_argument< duration< int, std::ratio< limit > >, all_calls >() );
      static_assert( check_argument< duration< int, std::ratio< limit + 1 > >, calls{} >() );

      // Wider representations expose both sides of PostgreSQL's 32-bit calendar limits.
      using wide_months = duration< std::int64_t, months::period >;
      using wide_days = duration< std::int64_t, days::period >;
      check_chrono< oid::interval >( wide_months( -2147483648LL ), "-2147483648 months" );
      check_chrono< oid::interval >( wide_days( 2147483647 ), "2147483647 days" );
      check_invalid_text( wide_months( -2147483649LL ) );
      check_invalid_text( wide_days( 2147483648LL ) );

      using elapsed = duration< std::int64_t, std::micro >;
      using unsigned_elapsed = duration< std::uint64_t, std::micro >;
      check_chrono< oid::interval >( elapsed::min(), "-9223372036854775808 microseconds" );
      check_chrono< oid::interval >( elapsed::max(), "9223372036854775807 microseconds" );
      check_chrono< oid::interval >( unsigned_elapsed( 42 ), "42 microseconds" );
      check_invalid_text( unsigned_elapsed::max() );
   }
}  // namespace

auto main() -> int
{
   check_dates();
   check_timestamps();
   check_time_of_day();
   check_intervals();
   check_custom_durations();
}
