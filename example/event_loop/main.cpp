// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../attempt.hpp"
#include "transaction.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   auto run_query( tao::pq::connection& c, const pg_usec_time_t deadline ) -> int
   {
      check_deadline( deadline );
      const auto tr = complete( c.transaction_start(), deadline );

      try {
         check_deadline( deadline );
         auto query = tr->execute_start( "SELECT $1::integer + $2", 19, 23 );
         const auto answer = complete( query, deadline ).as< int >();
         commit( *tr, deadline );
         return answer;
      }
      catch( ... ) {
         rollback_after_error( *tr, deadline );
         throw;
      }
   }
}  // namespace

auto main() -> int
{
   try {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto* info = connection_string ? connection_string : "";

      check_deadline( deadline );
      const auto connection = complete( tao::pq::connection::connect_start( info ), deadline );

      const auto answer = run_query( *connection, deadline );
      std::cout << answer << '\n';
      return ( answer == 42 ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const tao::pq::transaction_outcome_unknown& e ) {
      std::cerr << e.what() << "\nCheck whether the transaction committed before retrying.\n";
      return EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
