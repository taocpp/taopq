// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <exception>
#include <string_view>

#include <tao/pq/exception.hpp>

namespace
{
   void run()
   {
      try {
         try {
            throw tao::pq::connection_error( "connection lost" );
         }
         catch( ... ) {
            std::throw_with_nested( tao::pq::transaction_outcome_unknown( "commit failed" ) );
         }
      }
      catch( const tao::pq::transaction_outcome_unknown& e ) {
         // Diagnose a missing cause before rethrow_nested() calls std::terminate().
         const auto* nested = dynamic_cast< const std::nested_exception* >( &e );
         TEST_ASSERT( nested != nullptr );
         TEST_ASSERT( nested->nested_ptr() );
         try {
            std::rethrow_if_nested( e );
            TEST_FAILED;
         }
         catch( const tao::pq::connection_error& cause ) {
            TEST_ASSERT( std::string_view( cause.what() ) == "connection lost" );
         }
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
