// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_TRAITS_PAIR_HPP
#define TAO_PQ_RESULT_TRAITS_PAIR_HPP

#include <cstddef>
#include <type_traits>
#include <utility>

#include <tao/pq/result_traits.hpp>

template< tao::pq::internal::storable_result_element T, tao::pq::internal::storable_result_element U >
   requires( tao::pq::internal::composite_result_size< T, U > > 0 )
struct tao::pq::result_traits< std::pair< T, U > >
{
   using DT = std::remove_cv_t< T >;
   using DU = std::remove_cv_t< U >;

   static constexpr std::size_t size = internal::composite_result_size< T, U >;
   static constexpr bool self_contained = result_traits_self_contained< DT > && result_traits_self_contained< DU >;

   template< internal::result_row row_t >
      requires( internal::result_type_for< DT, row_t > && internal::result_type_for< DU, row_t > )
   [[nodiscard]] static auto from( const row_t& row ) -> std::pair< T, U >
   {
      return std::pair< T, U >( row.template get< DT >( 0 ), row.template get< DU >( result_traits_size< DT > ) );
   }
};

#endif
