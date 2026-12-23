// Copyright (c) 2020-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <string>
#include <string_view>
#include <tuple>

#include <tao/pq.hpp>

namespace example
{
   template< typename T >
   struct entry
   {
      const int id;
      T name;
   };

   struct label
   {
      std::string text;

      static auto from_taopq( const int id, const std::string& name ) -> label
      {
         return { std::to_string( id ) + " " + name };
      }
   };

   struct user
   {
      std::string name;
      int age;
      std::string planet;
   };

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

template< typename T >
inline constexpr bool tao::pq::is_aggregate< example::entry< T > > = true;

namespace
{
   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" ) );

      {
         const int id = 42;
         const std::string name = "Aurora";
         const example::entry< const std::string& > input{ id, name };
         const auto output = connection->execute( "SELECT $1::int, $2::text", input ).as< example::entry< const std::string > >();
         TEST_ASSERT( output.id == id );
         TEST_ASSERT( output.name == name );

         const auto result = connection->execute( "SELECT $1::int, $2::text", std::tie( id, name ) );
         const auto view = result.as< example::entry< std::string_view > >();
         TEST_ASSERT( view.name == name );
         TEST_ASSERT( view.name.data() == result.get( 0, 1 ) );
         TEST_ASSERT( result.map< int, std::string >().at( id ) == name );
         TEST_ASSERT( result.as< example::label >().text == "42 Aurora" );

         const auto rows = tao::pq::table_reader( connection->direct(), "COPY (SELECT 42, 'Aurora') TO STDOUT" ).list< example::entry< std::string > >();
         TEST_ASSERT( rows.size() == 1 );
         TEST_ASSERT( rows.front().id == id );
         TEST_ASSERT( rows.front().name == name );
      }

      connection->execute( "DROP TABLE IF EXISTS tao_aggregate_test" );
      connection->execute( "CREATE TABLE tao_aggregate_test ( name TEXT PRIMARY KEY, age INTEGER, planet TEXT )" );

      {
         const example::user u{
            .name = "R. Giskard Reventlov",
            .age = 42,
            .planet = "Aurora"
         };
         TEST_EXECUTE( connection->execute( "INSERT INTO tao_aggregate_test VALUES ( $1, $2, $3 )", u ) );
      }

      for( const example::user u : connection->execute( "SELECT name, age, planet FROM tao_aggregate_test" ) ) {
         TEST_ASSERT( u.name == "R. Giskard Reventlov" );
         TEST_ASSERT( u.age == 42 );
         TEST_ASSERT( u.planet == "Aurora" );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
