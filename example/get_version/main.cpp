#include "../connection_info.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

#include <tao/pq.hpp>

auto main() -> int
try {
   const auto connection = tao::pq::connection::create( connection_info() );
   const auto result = connection->execute( "SELECT version()" );
   std::cout << "PostgreSQL version: " << result.as< std::string >() << std::endl;
   return EXIT_SUCCESS;
}
catch( const std::exception& ) {
   std::cerr << "Could not read the PostgreSQL version. Check the connection settings.\n";
   return EXIT_FAILURE;
}
