// Copyright (c) 2019-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_GEN_HPP
#define TAO_PQ_INTERNAL_GEN_HPP

#include <array>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace tao::pq::internal
{
   // Clang 16 and 18 reject the dependent call in transaction_base with consteval.
   // All callers already require a constant expression.
   [[nodiscard]] constexpr auto column_count( const std::initializer_list< std::size_t > widths ) noexcept -> std::size_t
   {
      std::size_t count = 0;
      for( const auto width : widths ) {
         count += width;
      }
      return count;
   }

   template< typename, std::size_t... Ns >
   struct parameter_indices;

   template< std::size_t... Is, std::size_t... Ns >
   struct parameter_indices< std::index_sequence< Is... >, Ns... >
   {
      struct index
      {
         std::size_t outer;
         std::size_t inner;
      };

      // Map each flattened column to its parameter and the column within it.
      static constexpr auto indices = []() consteval {
         constexpr std::array< std::size_t, sizeof...( Ns ) > widths{ Ns... };
         std::array< index, sizeof...( Is ) > result{};
         std::size_t pos = 0;
         for( std::size_t i = 0; i < widths.size(); ++i ) {
            for( std::size_t j = 0; j < widths[ i ]; ++j ) {
               result[ pos++ ] = { i, j };
            }
         }
         return result;
      }();

      using outer_sequence = std::index_sequence< indices[ Is ].outer... >;
      using inner_sequence = std::index_sequence< indices[ Is ].inner... >;
   };

   template< std::size_t... Ns >
   using gen = parameter_indices< std::make_index_sequence< column_count( { Ns... } ) >, Ns... >;

}  // namespace tao::pq::internal

#endif
