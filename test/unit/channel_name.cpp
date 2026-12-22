// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/channel_name.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
   using tao::pq::internal::check_channel_name;
   using namespace std::string_view_literals;

   void reject( const std::string_view name )
   {
      try {
         check_channel_name( name );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
         return;
      }
   }

   void run()
   {
      reject( {} );
      reject( "\0"sv );
      reject( "a\0b"sv );
      reject( "a\0"sv );
      check_channel_name( "*" );
      check_channel_name( "select" );
      check_channel_name( "Mixed \"case\"!" );
      check_channel_name( std::string( 63, 'x' ) );
      reject( std::string( 64, 'x' ) );

      // The final UTF-8 character occupies two bytes.
      check_channel_name( std::string( 61, 'x' ) + "\xc3\xa9" );
      reject( std::string( 62, 'x' ) + "\xc3\xa9" );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
