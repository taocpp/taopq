// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_ATTEMPT_HPP
#define SRC_TEST_ATTEMPT_HPP

#include <stdexcept>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/socket_interest.hpp>

namespace tao::pq::internal
{
   template< typename T >
   inline constexpr bool valid_attempt = !std::is_default_constructible_v< T > && !std::is_copy_constructible_v< T > && !std::is_copy_assignable_v< T > && std::is_nothrow_move_constructible_v< T > && std::is_nothrow_move_assignable_v< T > && std::is_nothrow_destructible_v< T >;

   inline void wait_for_interest( const socket_interest interest, const pg_usec_time_t deadline )
   {
      if( ( interest.socket < 0 ) || !( interest.read || interest.write ) ) {
         throw std::logic_error( "invalid socket interest" );
      }
      if( ( PQgetCurrentTimeUSec() >= deadline ) || ( PQsocketPoll( interest.socket, interest.read, interest.write, deadline ) != 1 ) ) {
         throw std::runtime_error( "socket wait failed or timed out" );
      }
   }

   auto complete_attempt( auto&& attempt )
   {
      static_assert( std::is_same_v< decltype( std::as_const( attempt ).interest() ), socket_interest > );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         if( auto value = attempt.poll() ) {
            if constexpr( requires { value.has_value(); } ) {
               using value_type = typename decltype( value )::value_type;
               return value_type( std::move( *value ) );
            }
            else {
               return value;
            }
         }
         wait_for_interest( attempt.interest(), deadline );
      }
   }
}  // namespace tao::pq::internal

#endif
