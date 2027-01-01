// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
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
   namespace
   {
      void append_placeholders( std::string& sql, const placeholder_range range )
      {
         for( std::size_t i = 0; i < range.count; ++i ) {
            if( i != 0 ) {
               sql += ", ";
            }
            sql += '$';
            sql += std::to_string( range.first + i );
         }
      }
   }  // namespace

   auto placeholder( const std::size_t position ) -> std::string
   {
      return placeholders( { .first = position, .count = 1 } );
   }

   auto placeholders( const std::size_t count ) -> std::string
   {
      return placeholders( { .count = count } );
   }

   auto placeholders( const placeholder_range range ) -> std::string
   {
      const auto [ first, count ] = range;
      if( first == 0 ) {
         throw std::invalid_argument( "PostgreSQL parameter positions start at 1" );
      }
      if( ( first > PQ_QUERY_PARAM_MAX_LIMIT ) || ( count > ( PQ_QUERY_PARAM_MAX_LIMIT - first + 1 ) ) ) {
         throw std::length_error( std::format( "placeholder range exceeds PostgreSQL parameter limit {} (first: {}, count: {})", PQ_QUERY_PARAM_MAX_LIMIT, first, count ) );
      }
      std::string sql;
      append_placeholders( sql, range );
      return sql;
   }

   auto internal::row_placeholders( const placeholder_range range, const std::size_t columns ) -> std::string
   {
      std::string sql;
      for( std::size_t i = 0; i < range.count; i += columns ) {
         if( i != 0 ) {
            sql += ", ";
         }
         sql += '(';
         append_placeholders( sql, { .first = range.first + i, .count = columns } );
         sql += ')';
      }
      return sql;
   }

}  // namespace tao::pq
