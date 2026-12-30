// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/placeholder.hpp>

#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>

#include <libpq-fe.h>

namespace tao::pq
{
   auto placeholder( const std::size_t position ) -> std::string
   {
      return placeholders( 1, position );
   }

   auto placeholders( const std::size_t count, const std::size_t first ) -> std::string
   {
      if( first == 0 ) {
         throw std::invalid_argument( "PostgreSQL parameter positions start at 1" );
      }
      if( ( first > PQ_QUERY_PARAM_MAX_LIMIT ) || ( count > ( PQ_QUERY_PARAM_MAX_LIMIT - first + 1 ) ) ) {
         throw std::length_error( std::format( "placeholder range exceeds PostgreSQL parameter limit {} (first: {}, count: {})", PQ_QUERY_PARAM_MAX_LIMIT, first, count ) );
      }
      std::string sql;
      for( std::size_t i = 0; i < count; ++i ) {
         if( i != 0 ) {
            sql += ", ";
         }
         sql += '$';
         sql += std::to_string( first + i );
      }
      return sql;
   }

}  // namespace tao::pq
