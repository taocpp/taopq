// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto pool = tao::pq::connection_pool::create( connection_string ? connection_string : "", { .max_connections = 1 } );

      // Open the session at startup. Later checkouts get their own deadlines.
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 5 );
      if( !pool->add_connection( deadline ) ) {
         std::cerr << "No room for an idle connection.\n";
         return EXIT_FAILURE;
      }

      const auto original = pool->execute( "SHOW TimeZone" ).as< std::string >();
      {
         const auto connection = pool->connection();
         const auto tr = connection->transaction();

         // SET LOCAL expires at commit, even if the pool reuses this session.
         tr->execute( "SET LOCAL TIME ZONE 'UTC'" );
         const auto zone = tr->execute( "SHOW TimeZone" ).as< std::string >();
         tr->commit();

         std::cout << "In the transaction: " << zone << '\n';
         if( zone != "UTC" ) {
            return EXIT_FAILURE;
         }
      }  // Release the last owner before borrowing from the pool again.

      const auto restored = pool->execute( "SHOW TimeZone" ).as< std::string >();
      std::cout << "After commit: " << restored << '\n';
      return ( restored == original ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
