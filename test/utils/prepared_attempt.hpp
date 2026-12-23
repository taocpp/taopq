// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_PREPARED_ATTEMPT_HPP
#define SRC_TEST_PREPARED_ATTEMPT_HPP

#include <stdexcept>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

namespace tao::pq::internal
{
   auto complete_prepared_attempt( auto&& attempt )
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         if constexpr( std::is_same_v< decltype( attempt.poll() ), bool > ) {
            if( attempt.poll() ) {
               return;
            }
         }
         else if( auto value = attempt.poll() ) {
            return std::move( *value );
         }
         if( PQgetCurrentTimeUSec() >= deadline || PQsocketPoll( attempt.socket(), true, attempt.wait_for_write(), deadline ) != 1 ) {
            throw std::runtime_error( "prepared statement attempt timed out" );
         }
      }
   }

}  // namespace tao::pq::internal

#endif
