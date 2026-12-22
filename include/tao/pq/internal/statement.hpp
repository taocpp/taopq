// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_STATEMENT_HPP
#define TAO_PQ_INTERNAL_STATEMENT_HPP

#include <stdexcept>

#include <tao/pq/prepared.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq::internal
{
   // The caller must keep the SQL or prepared name stable through conversion and callbacks.
   struct statement
   {
      const char* value;
      bool is_prepared = false;

      template< text_type T >
      explicit statement( T& sql )
         : value( checked_c_str( sql ) )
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
