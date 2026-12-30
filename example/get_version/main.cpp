#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* database = std::getenv( "TAOPQ_TEST_DATABASE" );
      const auto connection = tao::pq::connection::create( database ? database : "" );
      const auto result = connection->execute( "SELECT version()" );
      std::cout << "PostgreSQL version: " << result.as< std::string >() << '\n';
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
