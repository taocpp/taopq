// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/chrono.hpp>

#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <tao/pq/internal/conversion.hpp>

namespace tao::pq::internal
{
   namespace
   {
      using namespace std::chrono;

      // PostgreSQL Julian day zero and the upper bound of std::chrono::year.
      constexpr auto first_date = year( -4713 ) / November / 24;
      constexpr auto last_date = year::max() / December / 31;

      template< typename T = int >
      auto digits( std::string_view& text, const std::size_t width ) -> T
      {
         if( ( text.size() < width ) || ( text.front() < '0' ) || ( text.front() > '9' ) ) {
            throw conversion_failure( "expected decimal digits" );
         }
         T value;
         const auto* begin = text.data();
         const auto* end = begin + width;
         const auto [ ptr, ec ] = std::from_chars( begin, end, value );
         if( ( ec != std::errc() ) || ( ptr != end ) ) {
            throw conversion_failure( "expected decimal digits" );
         }
         text.remove_prefix( width );
         return value;
      }

      void expect( std::string_view& text, const char ch )
      {
         if( !text.starts_with( ch ) ) {
            throw conversion_failure( std::format( "expected '{}'", ch ) );
         }
         text.remove_prefix( 1 );
      }

      auto date_part( std::string_view& text ) -> year_month_day
      {
         const bool bc = text.ends_with( " BC" );
         if( bc ) {
            text.remove_suffix( 3 );
         }
         const auto width = text.find( '-' );
         if( ( width < 4 ) || ( width > 5 ) ) {
            throw conversion_failure( "expected ISO date" );
         }
         const auto y = digits( text, width );
         expect( text, '-' );
         const auto m = digits( text, 2 );
         expect( text, '-' );
         const auto d = digits( text, 2 );
         if( ( y == 0 ) || ( y > 32767 ) ) {
            throw conversion_failure( "year outside supported range" );
         }
         // PostgreSQL's 1 BC is year zero in std::chrono.
         const auto date = year( bc ? 1 - y : y ) / m / d;
         if( !date.ok() || ( date < first_date ) ) {
            throw conversion_failure( "invalid or out-of-range date" );
         }
         return date;
      }

      auto fractional_seconds( std::string_view& text ) -> microseconds
      {
         if( !text.starts_with( '.' ) ) {
            return microseconds::zero();
         }
         text.remove_prefix( 1 );
         int fraction = digits( text, 1 );
         for( int i = 1; i < 6; ++i ) {
            fraction *= 10;
            if( !text.empty() && ( text.front() >= '0' ) && ( text.front() <= '9' ) ) {
               fraction += digits( text, 1 );
            }
         }
         return microseconds( fraction );
      }

      auto time_part( std::string_view& text ) -> microseconds
      {
         const auto h = digits( text, 2 );
         expect( text, ':' );
         const auto m = digits( text, 2 );
         expect( text, ':' );
         const auto s = digits( text, 2 );
         const auto value = hours( h ) + minutes( m ) + seconds( s ) + fractional_seconds( text );
         if( ( m >= 60 ) || ( s >= 60 ) || ( value > hours( 24 ) ) ) {
            throw conversion_failure( "invalid time of day" );
         }
         return value;
      }

      auto offset( std::string_view& text ) -> seconds
      {
         const bool negative = text.starts_with( '-' );
         expect( text, negative ? '-' : '+' );
         // PostgreSQL pads hours to two digits and uses a third only from 100.
         auto h = digits( text, 2 );
         if( ( h >= 10 ) && !text.empty() && ( text.front() != ':' ) ) {
            h = h * 10 + digits( text, 1 );
         }
         int m = 0;
         int s = 0;
         if( text.starts_with( ':' ) ) {
            text.remove_prefix( 1 );
            m = digits( text, 2 );
            if( text.starts_with( ':' ) ) {
               text.remove_prefix( 1 );
               s = digits( text, 2 );
            }
         }
         // POSIX session zones can reach 167:59:60 in either direction.
         // The default daylight saving adjustment adds another hour east.
         const auto value = hours( h ) + minutes( m ) + seconds( s );
         if( ( m > 59 ) || ( s > 59 ) || ( value > hours( negative ? 168 : 169 ) ) ) {
            throw conversion_failure( "invalid UTC offset" );
         }
         return negative ? -value : value;
      }

      auto date_text( const year_month_day date ) -> std::string
      {
         if( !date.ok() || ( date < first_date ) ) {
            throw std::invalid_argument( "invalid or out-of-range date" );
         }
         const int y = static_cast< int >( date.year() );
         return std::format( "{:04}-{:02}-{:02}", ( y <= 0 ) ? 1 - y : y, static_cast< unsigned >( date.month() ), static_cast< unsigned >( date.day() ) );
      }
   }  // namespace

   auto format_date( const std::chrono::year_month_day date ) -> std::string
   {
      return date_text( date ) + ( ( date.year() <= std::chrono::year( 0 ) ) ? " BC" : "" );
   }

   auto parse_date( std::string_view text ) -> std::chrono::year_month_day
   {
      const auto date = date_part( text );
      if( !text.empty() ) {
         throw conversion_failure( "unexpected trailing characters" );
      }
      return date;
   }

   auto format_time( const std::chrono::microseconds time ) -> std::string
   {
      using namespace std::chrono;
      if( ( time < microseconds::zero() ) || ( time > hours( 24 ) ) ) {
         throw std::invalid_argument( "time outside 00:00:00 to 24:00:00" );
      }
      const hh_mm_ss parts( time );
      return std::format( "{:02}:{:02}:{:02}.{:06}", parts.hours().count(), parts.minutes().count(), parts.seconds().count(), parts.subseconds().count() );
   }

   auto parse_time( std::string_view text ) -> std::chrono::microseconds
   {
      const auto value = time_part( text );
      if( !text.empty() ) {
         throw conversion_failure( "unexpected trailing characters" );
      }
      return value;
   }

   auto format_timestamp( const std::chrono::microseconds since_epoch, const bool utc ) -> std::string
   {
      using namespace std::chrono;
      // Truncating toward zero can leave a negative time of day before the epoch.
      const auto day_point = floor< days >( sys_time< microseconds >( since_epoch ) );
      if( ( day_point < sys_days( first_date ) ) || ( day_point > sys_days( last_date ) ) ) {
         throw std::invalid_argument( "timestamp outside supported calendar range" );
      }
      const year_month_day date( day_point );
      return date_text( date ) + ' ' + format_time( since_epoch - day_point.time_since_epoch() ) + ( utc ? "+00" : "" ) + ( ( date.year() <= std::chrono::year( 0 ) ) ? " BC" : "" );
   }

   auto parse_timestamp( std::string_view text, const bool utc ) -> std::chrono::microseconds
   {
      using namespace std::chrono;
      const auto date = date_part( text );
      expect( text, ' ' );
      const auto time = time_part( text );
      const auto zone = utc ? offset( text ) : seconds::zero();
      const auto value = sys_days( date ).time_since_epoch() + time - zone;
      if( !text.empty() ) {
         throw conversion_failure( "unexpected trailing characters" );
      }
      if( ( value < sys_days( first_date ).time_since_epoch() ) || ( value >= ( sys_days( last_date ) + days( 1 ) ).time_since_epoch() ) ) {
         throw conversion_failure( "timestamp outside supported calendar range" );
      }
      return value;
   }

   auto format_interval( const std::int64_t count, const interval_unit unit ) -> std::string
   {
      if( unit == interval_unit::microseconds ) {
         return std::format( "{} microseconds", count );
      }
      if( !std::in_range< std::int32_t >( count ) ) {
         throw std::invalid_argument( "interval outside PostgreSQL calendar range" );
      }
      return std::format( "{} {}", count, ( unit == interval_unit::months ) ? "months" : "days" );
   }

   namespace
   {
      auto interval_time( std::string_view text ) -> std::int64_t
      {
         const bool negative = text.starts_with( '-' );
         if( negative ) {
            text.remove_prefix( 1 );
         }
         const auto width = text.find( ':' );
         if( ( width < 2 ) || ( width > 10 ) ) {
            throw conversion_failure( "expected time-only interval" );
         }
         const auto h = digits< std::uint64_t >( text, width );
         expect( text, ':' );
         const auto m = digits( text, 2 );
         expect( text, ':' );
         const auto s = digits( text, 2 );
         const auto fraction = fractional_seconds( text );
         if( !text.empty() || ( m >= 60 ) || ( s >= 60 ) ) {
            throw conversion_failure( "expected time-only interval" );
         }
         // The magnitude of INT64_MIN needs an unsigned intermediate.
         constexpr std::uint64_t per_hour = 3600000000;
         constexpr auto max = static_cast< std::uint64_t >( std::numeric_limits< std::int64_t >::max() );
         if( h > ( max / per_hour ) ) {
            throw conversion_failure( "interval outside microsecond range" );
         }
         const auto magnitude = h * per_hour + static_cast< std::uint64_t >( ( minutes( m ) + seconds( s ) + fraction ).count() );
         if( negative && ( magnitude == ( max + 1 ) ) ) {
            return std::numeric_limits< std::int64_t >::min();
         }
         if( magnitude > max ) {
            throw conversion_failure( "interval outside microsecond range" );
         }
         const auto value = static_cast< std::int64_t >( magnitude );
         return negative ? -value : value;
      }

      auto calendar_count( std::string_view& text ) -> std::int64_t
      {
         std::int32_t count;
         const auto [ ptr, ec ] = std::from_chars( text.data(), text.data() + text.size(), count );
         if( ec != std::errc() ) {
            throw conversion_failure( "invalid or out-of-range calendar interval count" );
         }
         text.remove_prefix( static_cast< std::size_t >( ptr - text.data() ) );
         expect( text, ' ' );
         return count;
      }
   }  // namespace

   auto parse_interval( std::string_view text, const interval_unit unit ) -> std::int64_t
   {
      // PostgreSQL prints zero identically for all three fields.
      if( text == "00:00:00" ) {
         return 0;
      }
      if( unit == interval_unit::microseconds ) {
         return interval_time( text );
      }
      const auto count = calendar_count( text );
      if( unit == interval_unit::days ) {
         if( ( text != "day" ) && ( text != "days" ) ) {
            throw conversion_failure( "expected day-only interval" );
         }
         return count;
      }
      if( ( text == "mon" ) || ( text == "mons" ) ) {
         return count;
      }
      if( !text.starts_with( "year" ) ) {
         throw conversion_failure( "expected year and month interval" );
      }
      text.remove_prefix( text.starts_with( "years" ) ? 5 : 4 );
      auto total = count * 12;
      if( !text.empty() ) {
         expect( text, ' ' );
         total += calendar_count( text );
         if( ( text != "mon" ) && ( text != "mons" ) ) {
            throw conversion_failure( "expected year and month interval" );
         }
      }
      if( !std::in_range< std::int32_t >( total ) ) {
         throw conversion_failure( "interval outside PostgreSQL calendar range" );
      }
      return total;
   }

}  // namespace tao::pq::internal
