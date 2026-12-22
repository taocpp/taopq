// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>

#include <tao/pq/connection.hpp>
#include <tao/pq/connection_pool.hpp>

namespace
{
   void check_invalid( const auto& create, const std::string& info )
   {
      try {
         std::ignore = create( info );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& e ) {
         TEST_ASSERT( !std::string_view( e.what() ).contains( "secret" ) );
      }
   }
}  // namespace

auto main() -> int
{
   using namespace std::string_literals;
   // An unknown option also prevents a network attempt if validation regresses.
   for( const auto& info : { "taopq_unknown_option=secret\0dbname=test"s, "taopq_unknown_option=secret\0"s } ) {
      check_invalid( tao::pq::connection::create, info );
      check_invalid( []( const auto& s ) { return tao::pq::connection_pool::create( s ); }, info );
   }
   TEST_ASSERT( tao::pq::connection_pool::create( "" )->empty() );
   TEST_ASSERT( tao::pq::connection_pool::create( "dbname=test" )->empty() );
   return 0;
}
