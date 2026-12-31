// Copyright (c) 2020-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_AGGREGATE_HPP
#define TAO_PQ_PARAMETER_TRAITS_AGGREGATE_HPP

#include <concepts>
#include <tuple>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/aggregate.hpp>
#include <tao/pq/internal/composite_parameter_traits.hpp>
#include <tao/pq/is_aggregate.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/parameter_traits.hpp>

namespace tao::pq
{
   namespace internal
   {
      template< bool has_bit_fields, typename... Ts >
      inline constexpr bool has_character_buffer< aggregate_members< has_bit_fields, Ts... > > = ( has_character_buffer< Ts > || ... );

      template< typename T >
         requires pq::is_aggregate_parameter< T >
      inline constexpr bool has_character_buffer< T > = has_character_buffer< decltype( decompose_aggregate< true >( std::declval< T& >() ) ) >;

      template< typename T, typename = decltype( internal::tie_aggregate( std::declval< const T& >() ) ) >
      struct parameter_tie_aggregate;

      // Only actual members participate in parameter customization.
      template< typename T, typename... Ts >
         requires( composite_parameter< Ts... > && direct_parameters< const Ts&... > )
      struct parameter_tie_aggregate< T, std::tuple< Ts... > >
      {
         using result_t = std::tuple< Ts... >;
         using traits_t = composite_parameter_traits< std::tuple, Ts... >;
         const result_t result;
      };

   }  // namespace internal

   // The composite traits can borrow bit-field copies. Keep both bases together and prevent slicing.
   template< typename T >
      requires( is_aggregate_parameter< T > && requires { typename internal::parameter_tie_aggregate< T >::traits_t; } )
   struct parameter_traits< T >
      : private internal::parameter_tie_aggregate< T >,
        private internal::parameter_tie_aggregate< T >::traits_t
   {
   private:
      using typename internal::parameter_tie_aggregate< T >::result_t;
      using typename internal::parameter_tie_aggregate< T >::traits_t;

      template< typename... Ts >
      explicit parameter_traits( std::tuple< Ts... > members )
         : internal::parameter_tie_aggregate< T >{ std::make_from_tuple< result_t >( members ) },
           traits_t( members, this->result, std::index_sequence_for< Ts... >() )
      {}

   public:
      using traits_t::columns;
      using traits_t::self_contained;
      using traits_t::type;
      using traits_t::value;
      using traits_t::length;
      using traits_t::format;
      using traits_t::element;
      using traits_t::copy_to;

      template< typename U >
         requires( std::same_as< std::remove_reference_t< U >, T > && internal::has_character_buffer< T > )
      explicit parameter_traits( U&& t )
         : parameter_traits( internal::decompose_aggregate< false >( t ) )
      {}

      explicit parameter_traits( const T& t ) noexcept( noexcept( traits_t( this->result ) ) )
         : internal::parameter_tie_aggregate< T >{ internal::tie_aggregate( t ) },
           traits_t( this->result )
      {}

      parameter_traits( const parameter_traits& ) = delete;
      parameter_traits( parameter_traits&& ) = delete;
      auto operator=( const parameter_traits& ) -> parameter_traits& = delete;
      auto operator=( parameter_traits&& ) -> parameter_traits& = delete;
   };

}  // namespace tao::pq

#endif
