// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstdlib>
#include <exception>
#include <iostream>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );

      const auto rows = connection->execute(
         R"(SELECT 'ada' AS name, 'Ada Lovelace' AS "Name")" );
      const auto row = rows.at( 0 );
      const tao::pq::exact_name display_name( rows.name( 1 ) );

      const auto login = row[ "Name" ].view();
      const auto display = row[ display_name ].view();
      std::cout << login << " - " << display << '\n';
      return ( ( login == "ada" ) && ( display == "Ada Lovelace" ) ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
