#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );

      const auto result = connection->execute(
         "SELECT 'Hello, ' || $1", "Ada" );
      std::cout << result.as< std::string >() << '\n';

      connection->execute(
         "CREATE TEMP TABLE readers "
         "(name text PRIMARY KEY, city text)" );

      const auto insert = connection->prepare(
         "add_reader",
         "INSERT INTO readers (name, city) VALUES ($1, $2)" );

      const auto tr = connection->transaction();
      tr->execute( insert, "Ada", "London" )
         .expect_rows_affected( 1 );
      tr->execute( insert, "Grace", tao::pq::null )
         .expect_rows_affected( 1 );

      // Roll back just the duplicate insert by using a savepoint.
      const auto child = tr->subtransaction();
      try {
         child->execute( insert, "Ada", "Paris" );
         std::cerr << "Unexpectedly accepted a duplicate name.\n";
         return EXIT_FAILURE;
      }
      catch( const tao::pq::unique_violation& e ) {
         child->rollback();
         std::clog << "Expected duplicate name. "
                   << e.what() << '\n';
      }

      tr->commit();

      const auto rows = connection->execute(
         "SELECT name, city FROM readers ORDER BY name" );
      rows.expect_rows( 2 );

      for( const auto row : rows ) {
         const auto name = row[ "name" ].view();
         const auto city = row[ "city" ].optional< std::string >();
         std::cout << name << " - "
                   << city.value_or( "unknown" ) << '\n';
      }
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
