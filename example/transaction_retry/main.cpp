// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <tao/pq.hpp>

namespace
{
   void report_failure( const char* step, const std::exception_ptr& failure )
   {
      try {
         std::rethrow_exception( failure );
      }
      catch( const std::exception& e ) {
         std::cerr << step << " failed: " << e.what() << '\n';
      }
      catch( ... ) {
         std::cerr << step << " threw a non-standard exception\n";
      }
   }

   auto reserve( tao::pq::transaction& tr, const int quantity ) -> int
   {
      tr.require_database_transaction();
      const auto updated = tr.execute(
         "UPDATE inventory SET available = available - $1 "
         "WHERE available >= $1 RETURNING available",
         quantity );
      const auto available = updated.optional< int >();
      if( !available ) {
         throw std::runtime_error( "Insufficient stock" );
      }
      tr.execute( "INSERT INTO reservations (quantity) VALUES ($1)", quantity );
      return *available;
   }
}  // namespace

auto main() -> int
{
   try {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto conn = tao::pq::connection::create( connection_string ? connection_string : "" );

      // Keep one product in stock on this session, outside the retry loop.
      conn->execute( "CREATE TEMP TABLE inventory (available INTEGER NOT NULL)" );
      conn->execute( "CREATE TEMP TABLE reservations (quantity INTEGER NOT NULL)" );
      conn->execute( "INSERT INTO inventory (available) VALUES ($1)", 10 );

      std::size_t attempts = 0;
      const auto work = [ &attempts ]( const std::shared_ptr< tao::pq::transaction >& tr ) {
         ++attempts;
         const auto available = reserve( *tr, 3 );

         // C++ state survives rollback. Fail only the first attempt.
         if( attempts == 1 ) {
            tr->execute(
               "DO $$ BEGIN "
               "RAISE EXCEPTION 'simulated conflict' "
               "USING ERRCODE = '40001'; "
               "END $$" );
         }

         return available;
      };

      const auto remaining = conn->retry_transaction(
         work,
         { .max_attempts = 3,
           .transaction = { .isolation = tao::pq::isolation_level::serializable },
           .on_retry = []( const std::size_t attempt, const tao::pq::sql_error& e ) {
              std::cout << "Retry after attempt " << attempt << " (SQLSTATE " << e.sqlstate << ")\n";
           } } );

      // Only a confirmed commit makes the returned quantity final.
      const auto available = conn->execute( "SELECT available FROM inventory" ).as< int >();
      const auto reserved = conn->execute( "SELECT quantity FROM reservations" ).as< int >();
      std::cout << "Attempts: " << attempts << '\n'
                << "Available items: " << available << '\n'
                << "Reserved items: " << reserved << '\n';

      if( ( attempts != 2 ) || ( remaining != 7 ) || ( available != 7 ) || ( reserved != 3 ) ) {
         throw std::runtime_error( "Unexpected reservation after replay" );
      }
      return EXIT_SUCCESS;
   }
   catch( const tao::pq::transaction_outcome_unknown& e ) {
      std::cerr << e.what() << '\n'
                << "Check whether the reservation committed before retrying.\n";
      return EXIT_FAILURE;
   }
   catch( const tao::pq::rollback_failed& e ) {
      report_failure( "Reservation", e.original_exception );
      report_failure( "Rollback", e.rollback_exception );
      return EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
