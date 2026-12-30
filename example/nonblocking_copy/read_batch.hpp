// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_EXAMPLE_NONBLOCKING_COPY_READ_BATCH_HPP
#define TAOPQ_EXAMPLE_NONBLOCKING_COPY_READ_BATCH_HPP

#include "../attempt.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   auto read_batch( tao::pq::nonblocking_table_reader& reader, std::size_t& count, const pg_usec_time_t deadline ) -> tao::pq::copy_read_status
   {
      constexpr std::size_t row_budget = 64;
      for( std::size_t i = 0; i < row_budget; ++i ) {
         check_deadline( deadline );
         const auto status = reader.try_get_row();
         if( status != tao::pq::copy_read_status::row ) {
            return status;
         }
         const auto [ id, label ] = reader.row().pair< std::size_t, std::string >();
         ++count;
         if( ( id != count ) || ( label != ( "sample " + std::to_string( id ) ) ) ) {
            throw std::runtime_error( "unexpected sample" );
         }
      }
      return tao::pq::copy_read_status::row;
   }
}  // namespace

#endif
