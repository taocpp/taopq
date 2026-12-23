// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/chrono.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
   using namespace std::chrono;
   using namespace tao::pq;

   template< typename T >
   auto parse( const char* text ) -> T
   {
      static_assert( self_contained_result_type< T > );
      return result_traits< T >::from( text );
   }

   template< typename T >
   void reject( const char* text )
   {
      try {
         (void)parse< T >( text );
      }
      catch( const conversion_error& ) {
         return;
      }
      TEST_FAILED;
   }

   template< typename T >
   auto format_value( const T& value ) -> std::string
   {
      static_assert( parameter_type_direct< T > );
      static_assert( parameter_traits< T >::self_contained );
      static_assert( parameter_traits< T >::template format< 0 >() == 0 );
      return parameter_traits< T >( value ).template value< 0 >();
   }

   void reject_parameter( const auto& value )
   {
      try {
         (void)format_value( value );
      }
      catch( const std::invalid_argument& ) {
         return;
      }
      TEST_FAILED;
   }

   void run()
   {
      static_assert( !result_type< steady_clock::time_point > );
      static_assert( !parameter_type_direct< steady_clock::time_point > );
      static_assert( !result_type< duration< double > > );

      TEST_ASSERT( format_value( year( 0 ) / January / 1 ) == "0001-01-01 BC" );
      TEST_ASSERT( parse< year_month_day >( "0002-01-01 BC" ) == year( -1 ) / January / 1 );
      TEST_ASSERT( parse< year_month_day >( "32767-12-31" ) == year::max() / December / 31 );
      reject_parameter( 2023y / February / 29 );
      reject_parameter( year( -4713 ) / November / 23 );
      for( const auto* bad : { "", "0000-01-01", "32768-01-01", "4714-11-23 BC", "2000-13-01", "1900-02-29", "01/02/2000", "infinity", "-infinity", "2000-01-01x" } ) {
         reject< year_month_day >( bad );
      }

      using instant = sys_time< microseconds >;
      using local = local_time< microseconds >;
      TEST_ASSERT( format_value( instant( -1us ) ) == "1969-12-31 23:59:59.999999+00" );
      TEST_ASSERT( parse< instant >( "1970-01-01 05:45:00+05:45" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1969-12-31 23:50:39-00:09:21" ) == instant{} );
      TEST_ASSERT( parse< instant >( "1970-01-01 00:00:00.1+00" ) == instant( 100ms ) );
      TEST_ASSERT( parse< local >( "1969-12-31 23:59:59.999999" ) == local( -1us ) );
      reject< local >( "1970-01-01 00:00:00+00" );
      reject< instant >( "1970-01-01 00:00:00" );
      reject< instant >( "1970-01-01 00:00:00+16" );
      reject< instant >( "1970-01-01 00:00:00+15:60" );
      reject< instant >( "infinity" );
      reject< sys_seconds >( "1970-01-01 00:00:00.000001+00" );
      reject< sys_time< nanoseconds > >( "2500-01-01 00:00:00+00" );
      reject_parameter( sys_time< nanoseconds >( -1ns ) );
      reject_parameter( sys_seconds::max() );
      reject_parameter( instant::min() );
      reject_parameter( instant::max() );

      using clock_time = hh_mm_ss< microseconds >;
      TEST_ASSERT( parse< clock_time >( "24:00:00" ).to_duration() == 24h );
      TEST_ASSERT( format_value( clock_time( 1us ) ) == "00:00:00.000001" );
      reject_parameter( clock_time( -1us ) );
      reject_parameter( clock_time( 24h + 1us ) );
      reject_parameter( hh_mm_ss( 1ns ) );
      for( const auto* bad : { "24:00:00.1", "25:00:00", "12:60:00", "12:00:60", "12:00:00.", "12:00:00.1234567", "12:00:00+00" } ) {
         reject< clock_time >( bad );
      }
      reject< hh_mm_ss< minutes > >( "00:00:01" );

      TEST_ASSERT( parse< months >( "-1 years -2 mons" ) == months( -14 ) );
      TEST_ASSERT( parse< years >( "2 years" ) == years( 2 ) );
      TEST_ASSERT( parse< weeks >( "-14 days" ) == weeks( -2 ) );
      TEST_ASSERT( parse< days >( "00:00:00" ) == days::zero() );
      TEST_ASSERT( parse< months >( "00:00:00" ) == months::zero() );
      TEST_ASSERT( parse< microseconds >( "-2562047788:00:54.775808" ) == microseconds::min() );
      TEST_ASSERT( parse< microseconds >( "2562047788:00:54.775807" ) == microseconds::max() );
      reject< microseconds >( "2562047788:00:54.775808" );
      reject< microseconds >( "-2562047788:00:54.775809" );
      reject< microseconds >( "1 day 01:00:00" );
      reject< days >( "1 day 01:00:00" );
      reject< days >( "24:00:00" );
      reject< weeks >( "6 days" );
      reject< years >( "1 year 1 mon" );
      reject< months >( "1 mon 1 day" );
      reject< seconds >( "-00:00:00.1" );
      reject< duration< unsigned > >( "-00:00:01" );
      reject< duration< std::int8_t > >( "00:02:08" );
      reject_parameter( nanoseconds( 999 ) );
      reject_parameter( weeks::max() );
      reject_parameter( years::min() );
      reject_parameter( hours::max() );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
