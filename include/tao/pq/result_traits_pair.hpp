// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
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
private:
   using DT = std::remove_cv_t< T >;
   using DU = std::remove_cv_t< U >;

public:
   static constexpr std::size_t size = internal::composite_result_size< T, U >;
   static constexpr bool self_contained = result_traits_self_contained< DT > && result_traits_self_contained< DU >;

   template< internal::result_row Row >
      requires( internal::result_type_for< DT, Row > && internal::result_type_for< DU, Row > )
   [[nodiscard]] static auto from( const Row& row ) -> std::pair< T, U >
   {
      return std::pair< T, U >( row.template get< DT >( 0 ), row.template get< DU >( result_traits_size< DT > ) );
   }
};

#endif
