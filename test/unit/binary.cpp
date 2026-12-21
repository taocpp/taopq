// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <array>
#include <cstddef>
#include <string>

#include <tao/pq.hpp>

int main()
{
   std::array< unsigned char, 3 > data{ 0x41, 0x00, 0xff };
   const auto view = tao::pq::to_binary_view( data );
   const auto copy = tao::pq::to_binary( data );
   TEST_ASSERT( view.size() == data.size() );
   TEST_ASSERT( copy == tao::pq::binary{ std::byte{ 0x41 }, std::byte{ 0 }, std::byte{ 0xff } } );
   data[ 1 ] = 0x42;
   TEST_ASSERT( view[ 1 ] == std::byte{ 0x42 } );
   TEST_ASSERT( copy[ 1 ] == std::byte{ 0 } );

   TEST_ASSERT( tao::pq::to_binary_view( data.data() + 1, 2 ).data() == view.data() + 1 );
   TEST_ASSERT( tao::pq::to_binary( data.data() + 1, 2 ) == tao::pq::binary{ std::byte{ 0x42 }, std::byte{ 0xff } } );
   TEST_ASSERT( tao::pq::to_binary_view( data.data(), 0 ).empty() );
   TEST_ASSERT( tao::pq::to_binary( data.data(), 0 ).empty() );
   TEST_ASSERT( tao::pq::to_binary( "A" ) == tao::pq::binary{ std::byte{ 0x41 }, std::byte{ 0 } } );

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
