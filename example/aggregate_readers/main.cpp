#include <array>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <tao/pq.hpp>

struct reader
{
   std::string name;
   std::optional< std::string > city;
};

// Each reader supplies two parameters in member order.
template<>
inline constexpr bool tao::pq::is_aggregate< reader > = true;

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );

      connection->execute(
         "CREATE TEMP TABLE readers (name text, city text)" );

      // std::nullopt writes SQL NULL and reads back as an empty optional.
      const std::array input{
         reader{ "Ada", "London" },
         reader{ "Grace", std::nullopt }
      };
      tao::pq::parameter params;
      const auto rows = params.bind_rows( input );
      const auto inserted = connection->execute(
         "INSERT INTO readers (name, city) VALUES " + rows + " RETURNING name, city",
         params );

      const auto readers = inserted.as_container< std::vector< reader > >();

      // RETURNING does not guarantee row order.
      bool found_ada = false;
      bool found_grace = false;
      for( const auto& r : readers ) {
         found_ada |= ( r.name == "Ada" ) && ( r.city == "London" );
         found_grace |= ( r.name == "Grace" ) && !r.city;
         std::cout << r.name << " - " << r.city.value_or( "unknown" ) << '\n';
      }

      if( ( readers.size() != 2 ) || !found_ada || !found_grace ) {
         throw std::runtime_error( "Unexpected readers returned by INSERT." );
      }
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
