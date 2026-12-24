// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_EXAMPLE_CONNECTION_INFO_HPP
#define TAOPQ_EXAMPLE_CONNECTION_INFO_HPP

#include "../test/utils/getenv.hpp"

#include <string>

namespace
{
   auto connection_info() -> std::string
   {
      if( tao::pq::internal::getenv( "TAOPQ_REQUIRE_TEST_DATABASE", "" ) == "1" ) {
         return tao::pq::internal::test_database();
      }
      auto database = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "" );
      if( database.empty() ) {
         database = tao::pq::internal::getenv( "PGDATABASE", "" );
      }
      return database;
   }
}  // namespace

#endif
