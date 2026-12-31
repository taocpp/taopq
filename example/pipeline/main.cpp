// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <array>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   using group = std::array< int, 3 >;

   void send_group( tao::pq::pipeline& pl, const group& ids )
   {
      for( const int id : ids ) {
         pl.send( "INSERT INTO items (id) VALUES ($1)", id );
      }
      pl.sync();
   }

   void read_insert( tao::pq::pipeline& pl, const int id )
   {
      if( pl.get_result().status() != tao::pq::result_status::command_ok ) {
         throw std::runtime_error( "Expected a successful insert" );
      }
      std::cout << "Executed " << id << '\n';
   }

   void read_group( tao::pq::pipeline& pl, const group& ids )
   {
      for( const int id : ids ) {
         read_insert( pl, id );
      }
      pl.consume_sync();
   }

   void read_failed_group( tao::pq::pipeline& pl, const group& ids )
   {
      const auto& [ first, duplicate, skipped ] = ids;

      read_insert( pl, first );

      try {
         (void)pl.get_result();
         throw std::runtime_error( "Expected a duplicate key" );
      }
      catch( const tao::pq::unique_violation& e ) {
         std::cout << "Duplicate " << duplicate << " (SQLSTATE " << e.sqlstate << ")\n";
      }

      // Skipped commands still have a response before the marker.
      if( pl.get_result().status() != tao::pq::result_status::pipeline_aborted ) {
         throw std::runtime_error( "Expected a skipped insert" );
      }
      std::cout << "Skipped " << skipped << '\n';

      pl.consume_sync();
   }
}  // namespace

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto connection = tao::pq::connection::create( connection_string ? connection_string : "" );
      connection->execute( "CREATE TEMP TABLE items (id INTEGER PRIMARY KEY)" );

      constexpr group first{ 1, 2, 3 };
      constexpr group second{ 4, 4, 5 };
      constexpr group third{ 6, 7, 8 };

      const auto pl = connection->pipeline();
      send_group( *pl, first );
      send_group( *pl, second );

      // Keep at most two groups outstanding.
      read_group( *pl, first );
      send_group( *pl, third );

      // The third group is already queued when we discover the duplicate.
      read_failed_group( *pl, second );
      read_group( *pl, third );

      // An empty pipeline still owns command access.
      pl->finish();

      // The first insert of 4 executed, but the duplicate rolled it back.
      const auto rows = connection->execute( "SELECT id FROM items ORDER BY id" );
      const auto ids = rows.as_container< std::vector< int > >();
      std::cout << "Committed IDs:";
      for( const int id : ids ) {
         std::cout << ' ' << id;
      }
      std::cout << '\n';
      if( ids != std::vector< int >{ 1, 2, 3, 6, 7, 8 } ) {
         throw std::runtime_error( "Unexpected committed IDs" );
      }
      return EXIT_SUCCESS;
   }
   catch( const tao::pq::sql_error& e ) {
      std::cerr << "SQLSTATE " << e.sqlstate << ": " << e.what() << '\n';
      return EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
