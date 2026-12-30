// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_POLL_HPP
#define TAO_PQ_INTERNAL_POLL_HPP

#include <algorithm>
#include <chrono>
#include <limits>
#include <optional>

#include <tao/pq/poll.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq::internal
{
   [[nodiscard]] constexpr auto timeout_deadline( std::chrono::steady_clock::time_point start, std::chrono::milliseconds timeout ) noexcept -> std::chrono::steady_clock::time_point
   {
      using namespace std::chrono;
      // Bound the conversion to clock ticks as well as the addition, even for starts before the epoch.
      constexpr auto max_step = duration_cast< milliseconds >( steady_clock::duration::max() );
      while( timeout > milliseconds::zero() ) {
         const auto step = std::min( timeout, max_step );
         if( start > ( steady_clock::time_point::max() - step ) ) {
            return steady_clock::time_point::max();
         }
         start += step;
         timeout -= step;
      }
      return start;
   }

   // An unlimited wait still reports the operation start time to logging callbacks.
   struct deadline
   {
      std::chrono::steady_clock::time_point time;
      bool timed;
      // Only an absolute deadline prevents submission and stops buffered work.
      std::optional< std::chrono::steady_clock::time_point > absolute;

      [[nodiscard]] auto expired() const noexcept -> bool
      {
         return absolute && ( std::chrono::steady_clock::now() >= *absolute );
      }
   };

   void check_submission( const deadline* end );

   struct poll_interval
   {
      int milliseconds;
      bool capped;
   };

   [[nodiscard]] constexpr auto remaining_poll_interval( const std::chrono::steady_clock::time_point now, const std::chrono::steady_clock::time_point end ) noexcept -> poll_interval
   {
      using namespace std::chrono;
      if( end <= now ) {
         return { 0, false };
      }
      constexpr int limit = std::numeric_limits< int >::max();
      // Compare before subtracting because the full time span can exceed the clock's duration range.
      if( end > timeout_deadline( now, milliseconds( limit ) ) ) {
         return { limit, true };
      }
      return { static_cast< int >( ceil< milliseconds >( end - now ).count() ), false };
   }

   void check_connect_deadline( std::chrono::steady_clock::time_point deadline );
   [[nodiscard]] auto poll_connect( socket_interest interest, int timeout_ms ) -> pq::poll::status;

   [[nodiscard]] auto poll( socket_interest interest, std::optional< std::chrono::milliseconds > timeout ) -> pq::poll::status;

}  // namespace tao::pq::internal

#endif
