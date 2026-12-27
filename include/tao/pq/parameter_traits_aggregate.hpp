// Copyright (c) 2020-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_AGGREGATE_HPP
#define TAO_PQ_PARAMETER_TRAITS_AGGREGATE_HPP

#include <concepts>
#include <tuple>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/aggregate.hpp>
#include <tao/pq/is_aggregate.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/parameter_traits_tuple.hpp>

namespace tao::pq
{
   namespace internal
   {
      template< bool has_bit_fields, typename... Ts >
      inline constexpr bool has_character_buffer< aggregate_members< has_bit_fields, Ts... > > = ( has_character_buffer< Ts > || ... );

      template< typename T >
         requires pq::is_aggregate_parameter< T >
      inline constexpr bool has_character_buffer< T > = has_character_buffer< decltype( decompose_aggregate< true >( std::declval< T& >() ) ) >;

      template< typename T >
      struct parameter_tie_aggregate
      {
         using result_t = decltype( internal::tie_aggregate( std::declval< const T& >() ) );
         const result_t result;
      };

   }  // namespace internal

   template< typename T >
      requires( is_aggregate_parameter< T > && parameter_type_direct< const typename internal::parameter_tie_aggregate< T >::result_t& > )
   struct parameter_traits< T >
      : private internal::parameter_tie_aggregate< T >,
        public parameter_traits< typename internal::parameter_tie_aggregate< T >::result_t >
   {
      using typename internal::parameter_tie_aggregate< T >::result_t;

   private:
      template< typename... Ts >
      explicit parameter_traits( std::tuple< Ts... > members )
         : internal::parameter_tie_aggregate< T >{ std::make_from_tuple< result_t >( members ) },
           parameter_traits< result_t >( members, this->result, std::index_sequence_for< Ts... >() )
      {}

   public:
      template< typename U >
         requires( std::same_as< std::remove_reference_t< U >, T > && internal::has_character_buffer< T > )
      explicit parameter_traits( U&& t )
         : parameter_traits( internal::decompose_aggregate< false >( t ) )
      {}

      explicit parameter_traits( const T& t ) noexcept( noexcept( parameter_traits< result_t >( this->result ) ) )
         : internal::parameter_tie_aggregate< T >{ internal::tie_aggregate( t ) },
           parameter_traits< result_t >( this->result )
      {}

      // Member traits can borrow bit-field copies stored in this adapter.
      parameter_traits( const parameter_traits& ) = delete;
      parameter_traits( parameter_traits&& ) = delete;
      auto operator=( const parameter_traits& ) -> parameter_traits& = delete;
      auto operator=( parameter_traits&& ) -> parameter_traits& = delete;
   };

}  // namespace tao::pq

#endif
