#include "../connection_info.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

#include <tao/pq.hpp>

auto main() -> int
{
   const auto connection = tao::pq::connection::create( connection_info() );
   const auto result = connection->execute( "SELECT version()" );
   std::cout << "PostgreSQL version: " << result.as< std::string >() << std::endl;
   return EXIT_SUCCESS;
}
