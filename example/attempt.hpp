// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_EXAMPLE_ATTEMPT_HPP
#define TAOPQ_EXAMPLE_ATTEMPT_HPP

#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/socket_interest.hpp>

namespace
{
   [[nodiscard]] auto expired( const pg_usec_time_t deadline ) noexcept -> bool
   {
      return PQgetCurrentTimeUSec() >= deadline;
   }

   void check_deadline( const pg_usec_time_t deadline )
   {
      if( expired( deadline ) ) {
         throw std::runtime_error( "deadline expired" );
      }
   }

   // PQsocketPoll checks current readiness on every wait. An incomplete
   // operation may leave the socket ready. An edge-triggered adapter must
   // recheck readiness when arming the new interests, even on the same socket.
   void wait_for_socket( const tao::pq::socket_interest interest, const pg_usec_time_t deadline )
   {
      check_deadline( deadline );
      const auto ready = PQsocketPoll( interest.socket, interest.read, interest.write, deadline );

      if( ready < 0 ) {
         throw std::runtime_error( "socket wait failed" );
      }
      if( ( ready == 0 ) || expired( deadline ) ) {
         throw std::runtime_error( "deadline expired" );
      }
   }

   auto complete( auto&& attempt,
                  const pg_usec_time_t deadline )
   {
      while( true ) {
         check_deadline( deadline );

         // An attempt can finish on the first poll without a socket wait.
         if( auto value = attempt.poll() ) {
            if constexpr( requires { value.has_value(); } ) {
               using value_type = typename decltype( value )::value_type;
               return value_type( std::move( *value ) );
            }
            else {
               return value;
            }
         }

         // Each poll can change the socket and flags.
         wait_for_socket( attempt.interest(), deadline );
      }
   }
}  // namespace

#endif
