// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );

      const auto tr = connection->direct();
      constexpr int row_count = 100000;
      tr->send( "SELECT generate_series(1, $1)", row_count );

      // Choose the chunk size after send() and before the first get_result().
      tr->set_chunk_mode( { .rows_per_chunk = 256 } );

      std::size_t count = 0;
      std::int64_t sum = 0;
      while( true ) {
         const auto chunk = tr->get_result();

         // Wait for final success even after receiving the last row.
         if( chunk.status() == tao::pq::result_status::tuples_ok ) {
            break;
         }

         for( const int value : chunk.iter< int >() ) {
            sum += value;
         }
         count += chunk.size();
      }

      std::cout << count << " rows, sum = " << sum << '\n';
      constexpr auto expected = std::int64_t{ row_count } * ( row_count + 1 ) / 2;
      return ( ( count == row_count ) && ( sum == expected ) ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
