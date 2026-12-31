// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_CHRONO_HPP
#define TAO_PQ_INTERNAL_CHRONO_HPP

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace tao::pq::internal
{
   [[nodiscard]] auto format_date( std::chrono::year_month_day date ) -> std::string;
   [[nodiscard]] auto parse_date( std::string_view text ) -> std::chrono::year_month_day;

   [[nodiscard]] auto format_time( std::chrono::microseconds time ) -> std::string;
   [[nodiscard]] auto parse_time( std::string_view text ) -> std::chrono::microseconds;

   [[nodiscard]] auto format_timestamp( std::chrono::microseconds since_epoch, bool utc ) -> std::string;
   [[nodiscard]] auto parse_timestamp( std::string_view text, bool utc ) -> std::chrono::microseconds;

   enum class interval_unit
   {
      months,
      days,
      microseconds
   };

   [[nodiscard]] auto format_interval( std::int64_t count, interval_unit unit ) -> std::string;
   [[nodiscard]] auto parse_interval( std::string_view text, interval_unit unit ) -> std::int64_t;

}  // namespace tao::pq::internal

#endif
