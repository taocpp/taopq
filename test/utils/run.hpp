// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_RUN_HPP
#define SRC_TEST_RUN_HPP

#include <cstdio>
#include <cstdlib>
#include <exception>

namespace tao::pq::internal
{
   inline auto run_test( void ( *test )() ) noexcept -> int
   {
      try {
         test();
         return EXIT_SUCCESS;
      }
      // LCOV_EXCL_START
      catch( const std::exception& e ) {
         std::fprintf( stderr, "exception: %s\n", e.what() );
      }
      catch( ... ) {
         std::fputs( "unknown exception\n", stderr );
      }
      return EXIT_FAILURE;
      // LCOV_EXCL_STOP
   }

}  // namespace tao::pq::internal

#endif
