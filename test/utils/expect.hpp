// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_EXPECT_HPP
#define SRC_TEST_EXPECT_HPP

#include <cstdlib>
#include <iostream>
#include <source_location>
#include <stdexcept>

namespace tao::pq::internal
{
   template< typename Exception = std::logic_error >
   void expect( const auto& operation, const std::source_location location = std::source_location::current() )
   {
      try {
         (void)operation();
      }
      catch( const Exception& ) {
         return;
      }
      catch( ... ) {
         std::cerr << "Unexpected exception in [ " << location.file_name() << ':' << location.line() << " ]\n";
         throw;
      }
      std::cerr << "Expected an exception in [ " << location.file_name() << ':' << location.line() << " ]\n";
      std::exit( EXIT_FAILURE );
   }

}  // namespace tao::pq::internal

#endif
