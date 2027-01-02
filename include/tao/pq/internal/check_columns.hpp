// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_CHECK_COLUMNS_HPP
#define TAO_PQ_INTERNAL_CHECK_COLUMNS_HPP

#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <string_view>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/demangle.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq::internal
{
   inline void check_column( const std::size_t columns, const std::size_t column )
   {
      if( column >= columns ) {
         throw std::out_of_range( std::format( "column {} out of range [0, {})", column, columns ) );
      }
   }

   [[nodiscard]] inline auto require_column( const std::optional< std::size_t > column, const char* name ) -> std::size_t
   {
      if( !column ) {
         throw std::out_of_range( std::format( "column '{}' not found", name ) );
      }
      return *column;
   }

   inline void check_slice( const std::size_t columns, const std::size_t offset, const std::size_t count )
   {
      if( count == 0 ) {
         throw std::invalid_argument( "slice requires at least one column" );
      }
      if( ( offset > columns ) || ( count > ( columns - offset ) ) ) {
         throw std::out_of_range( std::format( "slice with offset {} and length {} out of range [0, {})", offset, count, columns ) );
      }
   }

   template< result_type T >
   void check_columns( const std::size_t columns, const std::string_view source )
   {
      if( result_traits_size< T > != columns ) {
         throw result_error( std::format( "datatype '{}' requires {} columns, but {} has {} columns", demangle< T >(), result_traits_size< T >, source, columns ) );
      }
   }

}  // namespace tao::pq::internal

#endif
