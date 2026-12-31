// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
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
   using tao::pq::internal::checked_channel_name;
   using namespace std::string_view_literals;

   void reject( auto&& name )
   {
      try {
         (void)checked_channel_name( name );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
         return;
      }
   }

   void run()
   {
      reject( std::string_view{} );
      reject( "\0"sv );
      reject( "a\0b"sv );
      reject( "a\0"sv );
      static_assert( checked_channel_name( "*" ) == "*" );
      static_assert( checked_channel_name( "select" ) == "select" );
      static_assert( checked_channel_name( "Mixed \"case\"!" ) == "Mixed \"case\"!" );
      const std::string limit( 63, 'x' );
      TEST_ASSERT( checked_channel_name( limit ).data() == limit.data() );
      reject( std::string( 64, 'x' ) );

      // The final UTF-8 character occupies two bytes.
      const auto utf8 = std::string( 61, 'x' ) + "\xc3\xa9";
      TEST_ASSERT( checked_channel_name( utf8 ) == utf8 );
      reject( std::string( 62, 'x' ) + "\xc3\xa9" );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
