#include "../connection_info.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <string>

#include <tao/pq.hpp>

struct reader
{
   std::string name;
   std::optional< std::string > city;
};

template<>
inline constexpr bool tao::pq::is_aggregate< reader > = true;

auto main() -> int
{
   try {
      const auto connection = tao::pq::connection::create( connection_info() );
      connection->execute(
         "CREATE TEMP TABLE readers (name text, city text)" );

      const auto rows = connection->execute(
         "INSERT INTO readers (name, city) "
         "VALUES ($1, $2), ($3, $4) "
         "RETURNING name, city",
         reader{ "Ada", "London" },
         reader{ "Grace", std::nullopt } );
      const auto readers = rows.vector< reader >();

      // RETURNING does not guarantee row order.
      bool found_ada = false;
      bool found_grace = false;
      for( const auto& r : readers ) {
         if( r.name == "Ada" && r.city == "London" ) {
            found_ada = true;
         }
         if( r.name == "Grace" && !r.city ) {
            found_grace = true;
         }
      }
      if( readers.size() != 2 || !found_ada || !found_grace ) {
         std::cerr << "Unexpected readers returned by INSERT.\n";
         return EXIT_FAILURE;
      }
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
