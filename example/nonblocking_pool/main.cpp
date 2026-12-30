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

   void check_deadline( const pg_usec_time_t deadline )
   {
      if( PQgetCurrentTimeUSec() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   struct request
   {
      operation watch;
      int value;
      std::optional< connection_pool_attempt > checkout;
      std::optional< query_attempt > query;

      // Return true when this request has completed successfully.
      auto poll() -> bool
      {
         if( checkout ) {
            check_deadline( watch.deadline );
            const auto c = checkout->poll();
            if( !c ) {
               watch.wait( checkout->interest() );
               return false;
            }
            checkout.reset();

            // The query attempt keeps the checkout alive when c goes out of scope.
            check_deadline( watch.deadline );
            query.emplace( c->execute_start( "SELECT $1::integer * 7", value ) );
         }

         // Poll immediately, even when checkout just completed.
         check_deadline( watch.deadline );
         const auto result = query->poll();
         if( !result ) {
            watch.wait( query->interest() );
            return false;
         }
         query.reset();

         // Completion releases the checkout. The result remains valid.
         const auto answer = result->as< int >();
         if( answer != ( value * 7 ) ) {
            throw std::runtime_error( "unexpected query result" );
         }
         std::cout << "Request " << value << " returned " << answer << '\n';
         return true;
      }
   };

   void run()
   {
      constexpr std::array requests{ 1, 2, 3, 4, 5, 6 };
      std::array< request, 2 > slots{};
      const auto* info = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto pool = connection_pool::create( info ? info : "", { .max_connections = slots.size() } );

      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      std::size_t next = 0;
      std::size_t completed = 0;

      const auto start_next = [ & ]( request& slot ) {
         if( next < requests.size() ) {
            check_deadline( deadline );
            slot.value = requests[ next++ ];
            slot.checkout.emplace( pool->connection_start() );
         }
         else {
            slot.watch.finish();
         }
      };

      // This loop is the pool's only borrower. Start both checkouts before waiting.
      for( auto& slot : slots ) {
         slot.watch.deadline = deadline;
         start_next( slot );
      }

      while( next_turn( { &slots[ 0 ].watch, &slots[ 1 ].watch } ) ) {
         for( auto& slot : slots ) {
            if( slot.watch.ready() && slot.poll() ) {
               ++completed;
               start_next( slot );
            }
         }
      }

      check_deadline( deadline );
      if( completed != requests.size() ) {
         throw std::runtime_error( "not all requests completed" );
      }
      if( pool->borrowed() != 0 ) {
         throw std::runtime_error( "pool still has outstanding checkouts" );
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
