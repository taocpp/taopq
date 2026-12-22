// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_STATEMENT_HPP
#define TAO_PQ_INTERNAL_STATEMENT_HPP

#include <stdexcept>

#include <tao/pq/internal/zsv.hpp>
#include <tao/pq/prepared.hpp>

namespace tao::pq::internal
{
   // Borrows the SQL or prepared name only until the send call returns.
   struct statement
   {
      const char* value;
      bool is_prepared = false;

      explicit statement( const zsv sql ) noexcept
         : value( sql.value )
      {}

      explicit statement( const prepared& id )
         : value( id.name().c_str() ),
           is_prepared( true )
      {
         // An empty moved-from name must never select libpq's unnamed statement.
         if( id.name().empty() ) {
            throw std::invalid_argument( "empty prepared statement name" );
         }
      }
   };

}  // namespace tao::pq::internal

#endif
