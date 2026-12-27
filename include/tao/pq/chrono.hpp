// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CHRONO_HPP
#define TAO_PQ_CHRONO_HPP

#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ratio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/chrono.hpp>
#include <tao/pq/internal/conversion.hpp>
#include <tao/pq/internal/demangle.hpp>
#include <tao/pq/internal/integer_type.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq::internal
{
   // Divide first so neither an inexact conversion nor an overflowing
   // intermediate can silently change the value.
   template< typename ratio_t, typename error_type, integer_type to_t, integer_type from_t >
   [[nodiscard]] auto scale_chrono( const from_t count ) -> to_t
   {
      if( !std::in_range< std::int64_t >( count ) ) {
         throw error_type( "chrono value outside supported range" );
      }
      const auto value = static_cast< std::int64_t >( count );
      if( value % ratio_t::den != 0 ) {
         throw error_type( "inexact chrono conversion" );
      }
      const auto quotient = value / ratio_t::den;
      if( quotient > std::numeric_limits< std::int64_t >::max() / ratio_t::num || quotient < std::numeric_limits< std::int64_t >::min() / ratio_t::num || !std::in_range< to_t >( quotient * ratio_t::num ) ) {
         throw error_type( "chrono value outside supported range" );
      }
      return static_cast< to_t >( quotient * ratio_t::num );
   }

   template< typename duration_t, typename period_t = std::micro >
   [[nodiscard]] auto to_ticks( const duration_t value ) -> std::int64_t
   {
      using ratio = std::ratio_divide< typename duration_t::period, period_t >;
      return scale_chrono< ratio, std::invalid_argument, std::int64_t >( value.count() );
   }

   template< typename duration_t, typename period_t = std::micro >
   [[nodiscard]] auto from_ticks( const std::int64_t count ) -> duration_t
   {
      using ratio = std::ratio_divide< period_t, typename duration_t::period >;
      return duration_t( scale_chrono< ratio, conversion_failure, typename duration_t::rep >( count ) );
   }

   // Keep the conversion ratio to microseconds representable in std::intmax_t.
   template< typename D >
   concept chrono_duration = integer_type< typename D::rep > && ( D::period::num <= std::numeric_limits< std::intmax_t >::max() / 1000000 );

   template< typename T >
   struct chrono_traits;

   template<>
   struct chrono_traits< std::chrono::year_month_day >
   {
      static constexpr auto type = oid::date;

      [[nodiscard]] static auto format( const std::chrono::year_month_day date ) -> std::string
      {
         return format_date( date );
      }

      [[nodiscard]] static auto parse( const std::string_view text ) -> std::chrono::year_month_day
      {
         return parse_date( text );
      }
   };

   template< typename clock_type, chrono_duration duration_t >
      requires( std::same_as< clock_type, std::chrono::system_clock > || std::same_as< clock_type, std::chrono::local_t > )
   struct chrono_traits< std::chrono::time_point< clock_type, duration_t > >
   {
      using value_type = std::chrono::time_point< clock_type, duration_t >;
      static constexpr bool utc = std::same_as< clock_type, std::chrono::system_clock >;
      static constexpr auto type = utc ? oid::timestamptz : oid::timestamp;

      [[nodiscard]] static auto format( const value_type value ) -> std::string
      {
         return format_timestamp( std::chrono::microseconds( to_ticks( value.time_since_epoch() ) ), utc );
      }

      [[nodiscard]] static auto parse( const std::string_view text ) -> value_type
      {
         return value_type( from_ticks< duration_t >( parse_timestamp( text, utc ).count() ) );
      }
   };

   // hh_mm_ss uses a decimal precision and can truncate non-decimal ticks.
   template< chrono_duration duration_t >
      requires( 1000000000 % duration_t::period::den == 0 )
   struct chrono_traits< std::chrono::hh_mm_ss< duration_t > >
   {
      using value_type = std::chrono::hh_mm_ss< duration_t >;
      static constexpr auto type = oid::time;

      [[nodiscard]] static auto format( const value_type& value ) -> std::string
      {
         if( value.is_negative() || value.hours() > std::chrono::hours( 24 ) ) {
            throw std::invalid_argument( "invalid time of day" );
         }
         return format_time( std::chrono::microseconds( to_ticks( value.to_duration() ) ) );
      }

      [[nodiscard]] static auto parse( const std::string_view text ) -> value_type
      {
         return value_type( from_ticks< duration_t >( parse_time( text ).count() ) );
      }
   };

   template< typename rep_t, typename period_t >
      requires chrono_duration< std::chrono::duration< rep_t, period_t > >
   struct chrono_traits< std::chrono::duration< rep_t, period_t > >
   {
      using value_type = std::chrono::duration< rep_t, period_t >;
      using period = typename value_type::period;
      static constexpr auto type = oid::interval;

      static constexpr auto unit = [] {
         using namespace std::chrono;
         if constexpr( std::same_as< period, years::period > || std::same_as< period, months::period > ) {
            return interval_unit::months;
         }
         if constexpr( std::same_as< period, weeks::period > || std::same_as< period, days::period > ) {
            return interval_unit::days;
         }
         return interval_unit::microseconds;
      }();

      using storage_period = std::conditional_t< unit == interval_unit::months, std::chrono::months::period, std::conditional_t< unit == interval_unit::days, std::chrono::days::period, std::micro > >;

      [[nodiscard]] static auto format( const value_type value ) -> std::string
      {
         return format_interval( to_ticks< value_type, storage_period >( value ), unit );
      }

      [[nodiscard]] static auto parse( const std::string_view text ) -> value_type
      {
         return from_ticks< value_type, storage_period >( parse_interval( text, unit ) );
      }
   };

   template< typename T >
   concept chrono_type = requires { chrono_traits< T >::type; };

}  // namespace tao::pq::internal

namespace tao::pq
{
   template< internal::chrono_type T >
   struct parameter_traits< T >
      : internal::owned_text_helper
   {
      explicit parameter_traits( const T& value )
         : internal::owned_text_helper( internal::chrono_traits< T >::format( value ) )
      {}

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return internal::chrono_traits< T >::type;
      }
   };

   template< internal::chrono_type T >
   struct result_traits< T >
      : internal::builtin_result< T >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static auto parse( const char* value ) -> T
      {
         try {
            return internal::chrono_traits< T >::parse( value );
         }
         catch( internal::conversion_failure& e ) {
            e.message = internal::value_message( internal::demangle< T >(), e.message, value );
            throw;
         }
      }
   };

}  // namespace tao::pq

#endif
