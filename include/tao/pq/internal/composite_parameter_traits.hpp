// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_COMPOSITE_PARAMETER_TRAITS_HPP
#define TAO_PQ_INTERNAL_COMPOSITE_PARAMETER_TRAITS_HPP

#include <concepts>
#include <cstddef>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/gen.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

namespace tao::pq::internal
{
   template< template< typename... > class Product, typename... Ts >
   class composite_parameter_traits
   {
      template< typename T >
      using traits = parameter_traits< std::decay_t< T > >;

      using input_t = Product< Ts... >;
      using storage_t = Product< traits< Ts >... >;
      using gen = internal::gen< traits< Ts >::columns... >;

      storage_t m_traits;

      template< typename T, typename U >
      [[nodiscard]] static auto member( T& input, U& stored ) noexcept -> auto&
      {
         if constexpr( has_character_buffer< T > ) {
            return input;
         }
         else {
            return stored;
         }
      }

      static constexpr bool unpack = std::same_as< input_t, std::tuple< Ts... > >;

      // Direct pair construction preserves the converting constructor's noexcept.
      template< typename V >
         requires( !unpack )
      [[nodiscard]] static auto make( V&& v ) noexcept( noexcept( storage_t( std::forward< V >( v ) ) ) ) -> storage_t
      {
         return storage_t( std::forward< V >( v ) );
      }

      // Unpack explicitly so a single element's traits never receive the entire tuple.
      template< typename V >
         requires unpack
      [[nodiscard]] static auto make( V&& v ) noexcept( noexcept( std::make_from_tuple< storage_t >( std::forward< V >( v ) ) ) ) -> storage_t
      {
         return std::make_from_tuple< storage_t >( std::forward< V >( v ) );
      }

      template< std::size_t I >
      using part_traits = std::tuple_element_t< gen::indices[ I ].outer, storage_t >;

      template< std::size_t I >
      static constexpr auto inner = gen::indices[ I ].inner;

      template< std::size_t I >
      [[nodiscard]] constexpr auto part() const noexcept -> const auto&
      {
         return std::get< gen::indices[ I ].outer >( m_traits );
      }

   protected:
      // Aggregate decomposition keeps bit-field copies in stored. Only
      // buffer references need to come from the original mutable input.
      template< typename V, std::size_t... Is >
      composite_parameter_traits( V& input, const input_t& stored, std::index_sequence< Is... > /*unused*/ )
         : m_traits( member( std::get< Is >( input ), std::get< Is >( stored ) )... )
      {}

   public:
      // Some standard libraries declare tuple's move constructor even for immovable elements.
      composite_parameter_traits( const composite_parameter_traits& ) = default;
      composite_parameter_traits( composite_parameter_traits&& )
         requires( all_true( { std::is_move_constructible_v< traits< Ts > >... } ) )
      = default;
      auto operator=( const composite_parameter_traits& ) -> composite_parameter_traits& = default;
      auto operator=( composite_parameter_traits&& ) -> composite_parameter_traits& = default;
      ~composite_parameter_traits() = default;

      // Preserve mutable buffers on lvalues and on rvalues that cannot forward every element.
      template< typename V >
         requires( std::same_as< std::remove_reference_t< V >, input_t > && has_character_buffer< input_t > && direct_parameters< const Ts&... > )
      explicit composite_parameter_traits( V&& v )
         requires( std::is_lvalue_reference_v< V > || !direct_parameters< Ts... > )
         : composite_parameter_traits( v, v, std::index_sequence_for< Ts... >() )
      {}

      // Converting the input could leave element traits borrowing a temporary pair or tuple.
      explicit composite_parameter_traits( const std::same_as< input_t > auto& v ) noexcept( noexcept( make( v ) ) )
         requires direct_parameters< const Ts&... >
         : m_traits( make( v ) )
      {}

      template< std::same_as< input_t > V >
         requires direct_parameters< Ts... >
      explicit composite_parameter_traits( V&& v ) noexcept( noexcept( make( std::forward< V >( v ) ) ) )
         : m_traits( make( std::forward< V >( v ) ) )
      {}

      static constexpr std::size_t columns = column_count( { traits< Ts >::columns... } );
      static constexpr bool self_contained = all_true( { traits< Ts >::self_contained... } );

      template< std::size_t I >
         requires has_static_type< part_traits< I >, inner< I > >
      [[nodiscard]] static constexpr auto type() noexcept( noexcept( part_traits< I >::template type< inner< I > >() ) ) -> oid
      {
         return part_traits< I >::template type< inner< I > >();
      }

      template< std::size_t I >
         requires( !has_static_type< part_traits< I >, inner< I > > )
      [[nodiscard]] constexpr auto type() const noexcept( noexcept( part< I >().template type< inner< I > >() ) ) -> oid
      {
         return part< I >().template type< inner< I > >();
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto value() const noexcept( noexcept( part< I >().template value< inner< I > >() ) ) -> const char*
      {
         return part< I >().template value< inner< I > >();
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto length() const noexcept( noexcept( part< I >().template length< inner< I > >() ) ) -> int
      {
         return part< I >().template length< inner< I > >();
      }

      template< std::size_t I >
         requires has_static_format< part_traits< I >, inner< I > >
      [[nodiscard]] static constexpr auto format() noexcept( noexcept( part_traits< I >::template format< inner< I > >() ) ) -> int
      {
         return part_traits< I >::template format< inner< I > >();
      }

      template< std::size_t I >
         requires( !has_static_format< part_traits< I >, inner< I > > )
      [[nodiscard]] constexpr auto format() const noexcept( noexcept( part< I >().template format< inner< I > >() ) ) -> int
      {
         return part< I >().template format< inner< I > >();
      }

      template< std::size_t I >
         requires( sizeof...( Ts ) == 1 && has_element< part_traits< I >, inner< I > > )
      void element( std::string& data ) const
      {
         part< I >().template element< inner< I > >( data );
      }

      template< std::size_t I >
         requires has_copy_to< part_traits< I >, inner< I > >
      void copy_to( std::string& data ) const
      {
         part< I >().template copy_to< inner< I > >( data );
      }
   };

}  // namespace tao::pq::internal

#endif
