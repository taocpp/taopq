// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <tuple>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );

      const auto tr = connection->transaction();
      tr->execute(
         "CREATE TEMP TABLE users "
         "(name text NOT NULL, age int NOT NULL)" );

      tao::pq::table_writer writer(
         tr, "COPY users (name, age) FROM STDIN" );
      writer.insert( "Morgan", 42 );
      writer.insert( "Tom", 41 );

      // Finish COPY before committing the enclosing transaction.
      const auto rows_written = writer.commit();
      tr->commit();

      std::cout << rows_written << " rows written\n";

      std::size_t rows_read = 0;
      tao::pq::table_reader reader(
         connection->direct(),
         "COPY users (name, age) TO STDOUT" );

      for( const auto [ name, age ] :
           reader.iter< std::tuple< std::string, int > >() ) {
         ++rows_read;
         std::cout << name << ' ' << age << '\n';
      }

      return ( ( rows_written == 2 ) && ( rows_read == rows_written ) ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
