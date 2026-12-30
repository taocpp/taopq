// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

// Run six independent queries on one thread with at most two connections.
// Keep pending work in the application and refill each slot as it finishes.

#include "../poll.hpp"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace multiplexed;
   using namespace tao::pq;

   struct request
   {
      operation watch;
      int value;
      std::optional< connection_pool_attempt > checkout;
      std::optional< query_attempt > query;
   };

   void check_deadline( const pg_usec_time_t deadline )
   {
      if( PQgetCurrentTimeUSec() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   auto advance( request& slot ) -> bool
   {
      if( slot.checkout ) {
         check_deadline( slot.watch.deadline );
         const auto c = slot.checkout->poll();
         if( !c ) {
            slot.watch.wait( slot.checkout->interest() );
            return false;
         }
         slot.checkout.reset();

         // The query keeps the checkout alive after c leaves this scope.
         check_deadline( slot.watch.deadline );
         slot.query.emplace( c->execute_start( "SELECT $1::integer * 7", slot.value ) );
      }

      check_deadline( slot.watch.deadline );
      const auto result = slot.query->poll();
      if( !result ) {
         slot.watch.wait( slot.query->interest() );
         return false;
      }
      slot.query.reset();

      // The completed query has released the connection. The result remains valid.
      const auto answer = result->as< int >();
      if( answer != ( slot.value * 7 ) ) {
         throw std::runtime_error( "unexpected query result" );
      }
      std::cout << "Request " << slot.value << " returned " << answer << '\n';
      return true;
   }

   void run()
   {
      constexpr std::array requests{ 1, 2, 3, 4, 5, 6 };
      std::array< request, 2 > slots{};
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto pool = connection_pool::create( info ? info : "", { .max_connections = slots.size() } );

      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      std::size_t next = 0;
      std::size_t completed = 0;
      const auto start = [ & ]( request& slot ) {
         if( next == requests.size() ) {
            slot.watch.finish();
            return;
         }

         check_deadline( deadline );
         slot.value = requests[ next++ ];
         slot.checkout.emplace( pool->connection_start() );
      };

      // This loop is the pool's only borrower. Start both checkouts before waiting.
      for( auto& slot : slots ) {
         slot.watch.deadline = deadline;
         start( slot );
      }

      while( next_turn( { &slots[ 0 ].watch, &slots[ 1 ].watch } ) ) {
         for( auto& slot : slots ) {
            if( slot.watch.ready() && advance( slot ) ) {
               ++completed;
               start( slot );
            }
         }
      }

      check_deadline( deadline );
      if( ( completed != requests.size() ) || ( pool->borrowed() != 0 ) ) {
         throw std::runtime_error( "unfinished requests or outstanding checkouts" );
      }
      std::cout << "Completed " << completed << " requests.\n";
   }
}  // namespace

auto main() -> int
{
   try {
      run();
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
