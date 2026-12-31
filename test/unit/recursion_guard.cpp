// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <stdexcept>
#include <string_view>
#include <type_traits>

#include <tao/pq/internal/recursion_guard.hpp>

namespace
{
   using tao::pq::internal::recursion_guard;

   static_assert( !std::is_copy_constructible_v< recursion_guard > );
   static_assert( !std::is_move_constructible_v< recursion_guard > );

   void run()
   {
      bool active = false;
      {
         const recursion_guard outer( active, "outer" );
         TEST_ASSERT( active );
         try {
            const recursion_guard nested( active, "nested" );
            TEST_FAILED;
         }
         catch( const std::logic_error& e ) {
            TEST_ASSERT( std::string_view( e.what() ) == "nested" );
            TEST_ASSERT( active );
         }
      }
      TEST_ASSERT( !active );
      try {
         const recursion_guard next( active, "next" );
         throw 42;
      }
      catch( int error ) {
         TEST_ASSERT( ( error == 42 ) && !active );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
