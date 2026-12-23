// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_TRANSACTION_ATTEMPT_HPP
#define SRC_TEST_TRANSACTION_ATTEMPT_HPP

#include <stdexcept>

#include <libpq-fe.h>

namespace tao::pq::internal
{
   auto complete_transaction_attempt( auto&& attempt )
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      auto value = attempt.poll();
      while( !value ) {
         if( PQgetCurrentTimeUSec() >= deadline || PQsocketPoll( attempt.socket(), true, attempt.wait_for_write(), deadline ) != 1 ) {
            throw std::runtime_error( "transaction attempt timed out" );
         }
         value = attempt.poll();
      }
      return value;
   }

}  // namespace tao::pq::internal

#endif
