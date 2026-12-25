// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_TRAITS_OPTIONAL_HPP
#define TAO_PQ_RESULT_TRAITS_OPTIONAL_HPP

#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>

#include <tao/pq/result_traits.hpp>

namespace tao::pq::internal
{
   template< typename T >
   concept optional_result = result_type< T > && !std::is_reference_v< T > && std::is_constructible_v< T, T >;

}  // namespace tao::pq::internal

template< tao::pq::internal::optional_result T >
struct tao::pq::result_traits< std::optional< T > >
{
   static constexpr std::size_t size = result_traits_size< T >;
   static constexpr bool self_contained = result_traits_self_contained< T >;

   [[nodiscard]] static auto null() noexcept -> std::optional< T >
   {
      return std::nullopt;
   }

   [[nodiscard]] static auto from( const char* value ) -> std::optional< T >
      requires result_type_direct< T >
   {
      return std::optional< T >( std::in_place, result_traits< T >::from( value ) );
   }

   template< internal::result_row Row >
      requires( result_type_composite< T > && internal::result_type_for< T, Row > )
   [[nodiscard]] static auto from( const Row& row ) -> std::optional< T >
   {
      for( std::size_t column = 0; column < row.columns(); ++column ) {
         if( !row.is_null( column ) ) {
            return std::optional< T >( std::in_place, result_traits< T >::from( row ) );
         }
      }
      return null();
   }
};

#endif
