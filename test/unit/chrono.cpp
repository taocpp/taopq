// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/chrono.hpp>

#include "utils/macros.hpp"
#include "utils/result_traits.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <ratio>

namespace
{
   using namespace std::chrono;
   using namespace tao::pq;
   using test::check_invalid_conversion;

   template< typename T >
   auto parse( const char* text ) -> T
   {
      static_assert( test::check_result< T, test::conversion::direct, test::lifetime::self_contained >() );
      return result_traits< T >::from( text );
   }

   void run()
   {
      static_assert( !result_type< steady_clock::time_point > );
      static_assert( !result_type< duration< double > > );
      static_assert( !result_type< sys_time< duration< double > > > );
      static_assert( !result_type< hh_mm_ss< duration< double > > > );

      TEST_ASSERT( parse< year_month_day >( "0002-01-01 BC" ) == ( year( -1 ) / January / 1 ) );
      TEST_ASSERT( parse< year_month_day >( "32767-12-31" ) == ( year::max() / December / 31 ) );
      for( const auto* bad : { "", "0000-01-01", "32768-01-01", "4714-11-23 BC", "2000-13-01", "1900-02-29", "01/02/2000", "infinity", "-infinity", "2000-01-01x" } ) {
         check_invalid_conversion< year_month_day >( bad );
      }

      using instant = sys_time< microseconds >;
      using local = local_time< microseconds >;
      TEST_ASSERT( parse< instant >( "1970-01-01 05:45:00+05:45" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1969-12-31 23:50:39-00:09:21" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1970-01-01 00:00:00.1+00" ) == instant( 100ms ) );
      TEST_ASSERT( parse< local >( "1969-12-31 23:59:59.999999" ) == local( -1us ) );
      TEST_ASSERT( parse< sys_seconds >( "1970-01-01 00:00:01+00" ) == sys_seconds( 1s ) );
      TEST_ASSERT( parse< sys_time< nanoseconds > >( "1970-01-01 00:00:00.000001+00" ) == sys_time< nanoseconds >( 1000ns ) );
      check_invalid_conversion< local >( "1970-01-01 00:00:00+00" );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00" );
      TEST_ASSERT( parse< instant >( "1970-01-01 16:00:00+16" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1969-12-31 07:00:00-17" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1970-01-05 04:23:45+100:23:45" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1969-12-25 00:00:00-168" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1970-01-08 01:00:00+169" ) == instant{} );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00-168:00:01" );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00+169:00:01" );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00+170" );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00+016" );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00+1000" );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00+100:00:60" );
      check_invalid_conversion< instant >( "1970-01-01 00:00:00+15:60" );
      check_invalid_conversion< instant >( "infinity" );
      check_invalid_conversion< sys_seconds >( "1970-01-01 00:00:00.000001+00" );
      check_invalid_conversion< sys_time< nanoseconds > >( "2500-01-01 00:00:00+00" );

      using clock_time = hh_mm_ss< microseconds >;
      TEST_ASSERT( parse< clock_time >( "24:00:00" ).to_duration() == 24h );
      TEST_ASSERT( parse< hh_mm_ss< minutes > >( "00:01:00" ).to_duration() == 1min );
      for( const auto* bad : { "24:00:00.1", "25:00:00", "12:60:00", "12:00:60", "12:00:00.", "12:00:00.1234567", "12:00:00+00" } ) {
         check_invalid_conversion< clock_time >( bad );
      }
      check_invalid_conversion< hh_mm_ss< minutes > >( "00:00:01" );

      TEST_ASSERT( parse< months >( "-1 years -2 mons" ) == months( -14 ) );
      TEST_ASSERT( parse< years >( "2 years" ) == years( 2 ) );
      TEST_ASSERT( parse< weeks >( "-14 days" ) == weeks( -2 ) );
      TEST_ASSERT( parse< days >( "00:00:00" ) == days::zero() );
      TEST_ASSERT( parse< months >( "00:00:00" ) == months::zero() );
      TEST_ASSERT( parse< hours >( "24:00:00" ) == 24h );
      TEST_ASSERT( parse< minutes >( "-00:31:00" ) == -31min );
      TEST_ASSERT( parse< seconds >( "-00:00:01" ) == -1s );
      TEST_ASSERT( parse< milliseconds >( "00:00:00.25" ) == 250ms );
      TEST_ASSERT( parse< microseconds >( "-2562047788:00:54.775808" ) == microseconds::min() );
      TEST_ASSERT( parse< microseconds >( "2562047788:00:54.775807" ) == microseconds::max() );
      TEST_ASSERT( parse< nanoseconds >( "00:00:00.000001" ) == 1000ns );
      check_invalid_conversion< microseconds >( "2562047788:00:54.775808" );
      check_invalid_conversion< microseconds >( "-2562047788:00:54.775809" );
      check_invalid_conversion< microseconds >( "1 day 01:00:00" );
      check_invalid_conversion< days >( "1 day 01:00:00" );
      check_invalid_conversion< days >( "24:00:00" );
      check_invalid_conversion< weeks >( "6 days" );
      check_invalid_conversion< years >( "1 year 1 mon" );
      check_invalid_conversion< months >( "1 mon 1 day" );
      check_invalid_conversion< seconds >( "-00:00:00.1" );

      TEST_ASSERT( parse< duration< unsigned > >( "00:00:01" ) == 1s );
      check_invalid_conversion< duration< unsigned > >( "-00:00:01" );
      TEST_ASSERT( parse< duration< std::int8_t > >( "00:02:07" ) == 127s );
      check_invalid_conversion< duration< std::int8_t > >( "00:02:08" );

      using thirds = duration< int, std::ratio< 1, 3 > >;
      static_assert( !result_type< hh_mm_ss< thirds > > );
      TEST_ASSERT( parse< thirds >( "00:00:01" ) == thirds( 3 ) );
      check_invalid_conversion< thirds >( "00:00:00.5" );

      constexpr auto limit = std::numeric_limits< std::intmax_t >::max() / 1000000;
      TEST_ASSERT( parse< duration< int, std::ratio< limit > > >( "00:00:00" ).count() == 0 );
      static_assert( !result_type< duration< int, std::ratio< limit + 1 > > > );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
