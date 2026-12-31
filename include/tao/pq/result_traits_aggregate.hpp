// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_TRAITS_AGGREGATE_HPP
#define TAO_PQ_RESULT_TRAITS_AGGREGATE_HPP

#include <cstddef>
#include <utility>

#include <tao/pq/internal/aggregate.hpp>
#include <tao/pq/internal/exclusive_scan.hpp>
#include <tao/pq/is_aggregate.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq
{
   namespace internal
   {
      template< typename T, typename = decltype( decompose_aggregate< true >( std::declval< const T& >() ) ) >
      struct aggregate_result
      {};

      // Initializing a bit-field from its declared type can silently truncate.
      template< typename T, result_element... Ts >
         requires( composite_result_size< Ts... > > 0 )
      struct aggregate_result< T, aggregate_members< false, Ts... > >
      {
         static constexpr std::size_t size = composite_result_size< Ts... >;
         static constexpr bool self_contained = ( result_traits_self_contained< Ts > && ... );

      private:
         template< typename Row, std::size_t... Ns >
         [[nodiscard]] static auto from_impl( const Row& row, std::index_sequence< Ns... > /*unused*/ )
         {
            return T{ row.template get< Ts >( Ns )... };
         }

      public:
         template< result_row Row >
            requires( result_type_for< Ts, Row > && ... )
         [[nodiscard]] static auto from( const Row& row ) -> T
         {
            return aggregate_result::from_impl( row, exclusive_scan_t< std::index_sequence< result_traits_size< Ts >... > >() );
         }
      };

   }  // namespace internal

   template< typename T >
      requires is_aggregate_result< T >
   struct result_traits< T >
      : internal::aggregate_result< T >
   {};

}  // namespace tao::pq

#endif
