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

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/chrono.hpp>
#include <tao/pq/internal/integer_type.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq::internal
{
   // Divide first so neither an inexact conversion nor an overflowing
   // intermediate can silently change the value.
   template< typename Ratio, typename Error, integer_type To, integer_type From >
   [[nodiscard]] auto scale_chrono( const From count ) -> To
   {
      if( !std::in_range< std::int64_t >( count ) ) {
         throw Error( "chrono value outside supported range" );
      }
      const auto value = static_cast< std::int64_t >( count );
      if( value % Ratio::den != 0 ) {
         throw Error( "inexact chrono conversion" );
      }
      const auto quotient = value / Ratio::den;
      if( quotient > std::numeric_limits< std::int64_t >::max() / Ratio::num || quotient < std::numeric_limits< std::int64_t >::min() / Ratio::num || !std::in_range< To >( quotient * Ratio::num ) ) {
         throw Error( "chrono value outside supported range" );
      }
      return static_cast< To >( quotient * Ratio::num );
   }

   template< typename Duration, typename Period = std::micro >
   [[nodiscard]] auto to_ticks( const Duration value ) -> std::int64_t
   {
      using ratio = std::ratio_divide< typename Duration::period, Period >;
      return scale_chrono< ratio, std::invalid_argument, std::int64_t >( value.count() );
   }

   template< typename Duration, typename Period = std::micro >
   [[nodiscard]] auto from_ticks( const std::int64_t count ) -> Duration
   {
      using ratio = std::ratio_divide< Period, typename Duration::period >;
      return Duration( scale_chrono< ratio, conversion_error, typename Duration::rep >( count ) );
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

   template< typename Clock, chrono_duration Duration >
      requires( std::same_as< Clock, std::chrono::system_clock > || std::same_as< Clock, std::chrono::local_t > )
   struct chrono_traits< std::chrono::time_point< Clock, Duration > >
   {
      using value_type = std::chrono::time_point< Clock, Duration >;
      static constexpr bool utc = std::same_as< Clock, std::chrono::system_clock >;
      static constexpr auto type = utc ? oid::timestamptz : oid::timestamp;

      [[nodiscard]] static auto format( const value_type value ) -> std::string
      {
         return format_timestamp( std::chrono::microseconds( to_ticks( value.time_since_epoch() ) ), utc );
      }

      [[nodiscard]] static auto parse( const std::string_view text ) -> value_type
      {
         return value_type( from_ticks< Duration >( parse_timestamp( text, utc ).count() ) );
      }
   };

   // hh_mm_ss uses a decimal precision and can truncate non-decimal ticks.
   template< chrono_duration Duration >
      requires( 1000000000 % Duration::period::den == 0 )
   struct chrono_traits< std::chrono::hh_mm_ss< Duration > >
   {
      using value_type = std::chrono::hh_mm_ss< Duration >;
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
         return value_type( from_ticks< Duration >( parse_time( text ).count() ) );
      }
   };

   template< typename Rep, typename Period >
      requires chrono_duration< std::chrono::duration< Rep, Period > >
   struct chrono_traits< std::chrono::duration< Rep, Period > >
   {
      using value_type = std::chrono::duration< Rep, Period >;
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
   {
   private:
      std::string m_text;

   public:
      explicit parameter_traits( const T& value )
         : m_text( internal::chrono_traits< T >::format( value ) )
      {}

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = true;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return internal::chrono_traits< T >::type;
      }

      template< std::size_t I >
      [[nodiscard]] auto value() const noexcept -> const char*
      {
         return m_text.c_str();
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      void element( std::string& data ) const
      {
         internal::array_append( data, m_text );
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         internal::table_writer_append( data, m_text );
      }
   };

   template< internal::chrono_type T >
   struct result_traits< T >
   {
      static constexpr bool self_contained = true;

      [[nodiscard]] static auto from( const char* value ) -> T
      {
         return internal::chrono_traits< T >::parse( value );
      }
   };

}  // namespace tao::pq

#endif
