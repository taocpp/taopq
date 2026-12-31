// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/native_result.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <type_traits>
#include <utility>

#include <libpq-fe.h>

namespace
{
   using tao::pq::internal::native_result;

   static_assert( std::is_nothrow_default_constructible_v< native_result > );
   static_assert( std::is_nothrow_move_constructible_v< native_result > );
   static_assert( std::is_nothrow_move_assignable_v< native_result > );
   static_assert( !std::is_copy_constructible_v< native_result > );
   static_assert( !std::is_copy_assignable_v< native_result > );

   void run()
   {
      native_result result;
      TEST_ASSERT( !result );
      result.reset( PQmakeEmptyPGresult( nullptr, PGRES_COMMAND_OK ) );
      TEST_ASSERT( result );
      const auto* raw = result.get();
      native_result moved( std::move( result ) );
      TEST_ASSERT( !result && ( moved.get() == raw ) );

      result.reset( PQmakeEmptyPGresult( nullptr, PGRES_TUPLES_OK ) );
      TEST_ASSERT( result );
      result = std::move( moved );
      TEST_ASSERT( !moved && ( result.get() == raw ) );
      TEST_ASSERT( PQresultStatus( result.get() ) == PGRES_COMMAND_OK );
      result.reset();
      TEST_ASSERT( !result );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
