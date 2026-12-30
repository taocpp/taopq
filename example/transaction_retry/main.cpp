// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto conn = tao::pq::connection::create( connection_string ? connection_string : "" );

      // Keep one product in stock on this session, outside the retry loop.
      conn->execute( "CREATE TEMP TABLE inventory (available INTEGER NOT NULL)" );
      conn->execute( "CREATE TEMP TABLE reservations (quantity INTEGER NOT NULL)" );
      conn->execute( "INSERT INTO inventory (available) VALUES ($1)", 10 );

      using tr_ptr = std::shared_ptr< tao::pq::transaction >;
      std::size_t attempts = 0;
      const auto reserve =
         [ &attempts, quantity = 3 ]( const tr_ptr& tr ) {
            ++attempts;
            const auto result = tr->execute(
               "UPDATE inventory SET available = available - $1 "
               "WHERE available >= $1 RETURNING available",
               quantity );
            if( result.empty() ) {
               throw std::runtime_error( "Insufficient stock" );
            }
            tr->execute( "INSERT INTO reservations (quantity) VALUES ($1)", quantity );

            // The C++ counter survives rollback. Simulate a conflict only once,
            // after both writes, so we can see whether either survived.
            if( attempts == 1 ) {
               tr->execute( "DO $$ BEGIN "
                            "RAISE EXCEPTION 'simulated conflict' USING ERRCODE = '40001'; "
                            "END $$" );
            }
            return result.as< int >();
         };

      const auto remaining = conn->retry_transaction(
         reserve,
         { .max_attempts = 3,
           .isolation = tao::pq::isolation_level::serializable,
           .on_retry = []( const std::size_t attempt, const tao::pq::sql_error& e ) {
              std::cout << "Retry after attempt " << attempt << " (SQLSTATE " << e.sqlstate << ")\n";
           } } );

      // Only a confirmed commit makes the returned quantity final.
      const auto available = conn->execute( "SELECT available FROM inventory" ).as< int >();
      const auto reservations = conn->execute( "SELECT quantity FROM reservations" );
      std::cout << "Attempts: " << attempts << '\n'
                << "Available items: " << available << '\n'
                << "Reservations: " << reservations.size() << '\n';

      if( ( attempts != 2 ) || ( remaining != 7 ) || ( available != 7 ) ) {
         throw std::runtime_error( "Expected seven items after two attempts" );
      }
      if( ( reservations.size() != 1 ) || ( reservations.as< int >() != 3 ) ) {
         throw std::runtime_error( "Expected one reservation for three items" );
      }
      return EXIT_SUCCESS;
   }
   catch( const tao::pq::transaction_outcome_unknown& e ) {
      std::cerr << e.what() << '\n'
                << "Check whether the reservation committed before retrying.\n";
      return EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
