#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

#include <tao/pq.hpp>

struct user
{
   std::string name;
   unsigned age;
   std::string planet;
};

// Parameters and result columns follow member declaration order.
template<>
inline constexpr bool tao::pq::is_aggregate< user > = true;

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto conn = tao::pq::connection::create( connection_string ? connection_string : "" );

      conn->execute(
         "CREATE TEMP TABLE users (name text PRIMARY KEY, "
         "age integer NOT NULL, planet text NOT NULL)" );

      const auto insert = conn->prepare(
         "users.insert",
         "INSERT INTO users (name, age, planet) "
         "VALUES ($1, $2, $3)" );

      conn->execute( insert, user{ "Ada", 36, "Earth" } )
         .expect_rows_affected( 1 );
      conn->execute( insert, user{ "Grace", 85, "Earth" } )
         .expect_rows_affected( 1 );

      const auto rows = conn->execute(
         "SELECT name, age, planet FROM users ORDER BY name" );
      rows.expect_rows( 2 );

      for( const auto u : rows.iter< user >() ) {
         std::cout << u.name << " from " << u.planet << " was "
                   << u.age << " years old.\n";
      }
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
