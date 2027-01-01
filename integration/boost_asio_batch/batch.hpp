// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_BOOST_ASIO_BATCH_BATCH_HPP
#define TAOPQ_INTEGRATION_BOOST_ASIO_BATCH_BATCH_HPP

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

namespace
{
   auto read_batch( tao::pq::nonblocking_table_reader& reader,
                    int& total ) -> tao::pq::task< bool >
   {
      for( int i = 0; i < 256; ++i ) {
         if( !co_await reader.co_get_row() ) {
            // Only the final server response confirms success.
            co_return false;
         }
         total += reader.row().as< int >();
      }
      // A full batch needs another read, even at an exact multiple of 256.
      co_return true;
   }
}  // namespace

#endif
