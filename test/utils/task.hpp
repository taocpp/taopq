// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_TASK_HPP
#define SRC_TEST_TASK_HPP

#include <cstddef>
#include <utility>

#include <tao/pq/task.hpp>

namespace tao::pq::internal
{
   struct move_failure
   {};

   struct task_value
   {
      int remaining;

      // Delivery may allocate storage, but T need not support new T.
      static auto operator new( std::size_t ) -> void* = delete;

      // Allow the move into the promise so that zero fails on extraction in poll().
      explicit( false ) task_value( const int moves_after_return ) noexcept
         : remaining( moves_after_return + 1 )
      {}

      task_value( const task_value& ) = delete;
      task_value( task_value&& other ) noexcept( false )  // NOLINT(bugprone-exception-escape)
         : remaining( other.remaining - 1 )
      {
         if( remaining < 0 ) {
            throw move_failure();
         }
      }

      void operator=( const task_value& ) = delete;
      void operator=( task_value&& ) = delete;
      ~task_value() = default;
   };

   inline auto make_value( const int moves ) -> task< task_value >
   {
      co_return moves;
   }

   inline auto recover_extraction( task< task_value > child ) -> task< bool >
   {
      try {
         (void)co_await std::move( child );
      }
      catch( const move_failure& ) {
         co_return true;
      }
      co_return false;
   }

}  // namespace tao::pq::internal

#endif
