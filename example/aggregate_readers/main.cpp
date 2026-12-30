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

template<>
inline constexpr bool tao::pq::is_aggregate< reader > = true;

namespace
{
   void check_readers( const std::vector< reader >& readers )
   {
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
         throw std::runtime_error( "Unexpected readers returned by INSERT." );
      }
   }
}  // namespace

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );
      connection->execute(
         "CREATE TEMP TABLE readers (name text, city text)" );

      const auto rows = connection->execute(
         "INSERT INTO readers (name, city) "
         "VALUES ($1, $2), ($3, $4) "
         "RETURNING name, city",
         reader{ "Ada", "London" },
         reader{ "Grace", std::nullopt } );
      const auto readers = rows.vector< reader >();

      for( const auto& r : readers ) {
         std::cout << r.name << " - " << r.city.value_or( "unknown" ) << '\n';
      }
      check_readers( readers );
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
