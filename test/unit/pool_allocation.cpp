// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>
#include <utility>

#include <tao/pq/internal/pool.hpp>

namespace
{
   thread_local int allocations_before_failure = -1;

   void check_allocation()
   {
      if( allocations_before_failure == 0 ) {
         allocations_before_failure = -1;
         throw std::bad_alloc();
      }
      if( allocations_before_failure > 0 ) {
         --allocations_before_failure;
      }
   }

   int destroyed = 0;

   struct item
   {
      [[nodiscard]] auto created_at() const noexcept -> std::chrono::steady_clock::time_point
      {
         return {};
      }

      ~item()
      {
         ++destroyed;
      }
   };

   struct test_pool final
      : tao::pq::internal::pool< item >
   {
      mutable int discarded = 0;

      test_pool()
         : pool( 1 )
      {}

      [[nodiscard]] auto add() -> bool
      {
         return add_idle( [] {}, []( item& ) {}, []( item& ) {} );
      }

      [[nodiscard]] auto v_create() const -> std::unique_ptr< item > override
      {
         return std::make_unique< item >();
      }

      [[nodiscard]] auto v_is_valid( item& ) const noexcept -> bool override
      {
         return true;
      }

      void v_on_discard( item& ) const noexcept override
      {
         // The discard callback must run outside the pool lock.
         TEST_ASSERT( empty() );
         TEST_ASSERT( statistics().processing == 1 );
         ++discarded;
      }
   };

}  // namespace

// Fail one scalar allocation during the last borrower's reset.
#ifdef TAOPQ_TEST_WRAP_NEW
extern "C" auto real_new( std::size_t ) -> void* asm( "__real__Znwm" );
extern "C" auto wrap_new( std::size_t ) -> void* asm( "__wrap__Znwm" );

extern "C" auto wrap_new( const std::size_t size ) -> void*
{
   check_allocation();
   return real_new( size );
}
#else
auto operator new( const std::size_t size ) -> void*
{
   check_allocation();
   if( auto* p = std::malloc( size == 0 ? 1 : size ) ) {
      return p;
   }
   throw std::bad_alloc();
}

// Inlining this replacement makes GCC diagnose a mismatched new/free pair.
#ifdef __GNUC__
[[gnu::noinline]]
#endif
void operator delete( void* p ) noexcept
{
   std::free( p );
}

void operator delete( void* p, std::size_t ) noexcept
{
   ::operator delete( p );
}

#endif

auto main() -> int
{
   auto pool = std::make_shared< test_pool >();
   // Failure to allocate the object or its shared control block frees the reservation.
   for( int i = 0; i < 2; ++i ) {
      allocations_before_failure = i;
      try {
         static_cast< void >( pool->get() );
         TEST_FAILED;
      }
      catch( const std::bad_alloc& ) {
      }
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( pool->discarded == 0 );
      TEST_ASSERT( destroyed == i );
   }
   destroyed = 0;

   // Returning an item allocates a list node and a new shared ownership control block.
   for( int i = 0; i < 2; ++i ) {
      auto borrowed = pool->get();
      allocations_before_failure = i;
      borrowed.reset();
      const auto remaining = std::exchange( allocations_before_failure, -1 );
      TEST_ASSERT( remaining == -1 );
      TEST_ASSERT( pool->attached() == 0 );
      TEST_ASSERT( pool->empty() );
      TEST_ASSERT( pool->statistics().total() == 0 );
      TEST_ASSERT( pool->discarded == i + 1 );
      TEST_ASSERT( destroyed == i + 1 );
   }

   pool->get().reset();
   TEST_ASSERT( pool->size() == 1 );
   pool->get().reset();
   TEST_ASSERT( pool->size() == 1 );
   TEST_ASSERT( pool->attached() == 0 );
   TEST_ASSERT( pool->discarded == 2 );
   TEST_ASSERT( destroyed == 2 );
   pool.reset();
   TEST_ASSERT( destroyed == 3 );

   // Explicit creation also needs an idle list node. Both reservations must
   // be available again after any of these allocations fails.
   pool = std::make_shared< test_pool >();
   for( int i = 0; i < 3; ++i ) {
      allocations_before_failure = i;
      try {
         static_cast< void >( pool->add() );
         TEST_FAILED;
      }
      catch( const std::bad_alloc& ) {
      }
      TEST_ASSERT( pool->statistics().total() == 0 );
   }
   TEST_ASSERT( pool->add() );
   allocations_before_failure = 0;
   try {
      static_cast< void >( pool->snapshot() );
      TEST_FAILED;
   }
   catch( const std::bad_alloc& ) {
   }
   TEST_ASSERT( pool->size() == 1 );
   TEST_ASSERT( pool->snapshot().idle_created_at.size() == 1 );
   return 0;
}
