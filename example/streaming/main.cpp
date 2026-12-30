// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );
      const auto tr = connection->direct();
      constexpr int row_count = 100000;
      constexpr int chunk_size = 256;
      tr->send( "SELECT generate_series(1, $1)", row_count );
      tr->set_chunk_mode( chunk_size );

      std::size_t count = 0;
      std::int64_t sum = 0;
      while( true ) {
         const auto chunk = tr->get_result();
         // Wait for final success even after receiving the last row.
         if( chunk.status() == tao::pq::result_status::tuples_ok ) {
            break;
         }
         if( chunk.size() > chunk_size ) {
            throw std::runtime_error( "unexpected chunk size" );
         }
         for( const auto& row : chunk ) {
            sum += row.as< int >();
         }
         count += chunk.size();
      }

      std::cout << count << " rows, sum = " << sum << '\n';
      constexpr auto expected = std::int64_t{ row_count } * ( row_count + 1 ) / 2;
      return count == row_count && sum == expected ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
