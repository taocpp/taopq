// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <cstddef>
#include <string>

#include <tao/pq.hpp>

int main()
{
   using traits = tao::pq::result_traits< tao::pq::binary >;

   TEST_ASSERT( traits::from( "\\x" ).empty() );

   constexpr char digits[] = "0123456789abcdef";
   std::string hex = "\\x";
   tao::pq::binary expected;
   for( unsigned i = 0; i < 256; ++i ) {
      hex += digits[ i >> 4 ];
      hex += digits[ i & 15 ];
      expected.push_back( static_cast< std::byte >( i ) );
   }
   TEST_ASSERT( traits::from( hex.c_str() ) == expected );

   TEST_THROWS( traits::from( "00" ) );
   TEST_THROWS( traits::from( "\\x0" ) );
   TEST_THROWS( traits::from( "\\x00g0" ) );
   TEST_THROWS( traits::from( "\\x000g" ) );
}
