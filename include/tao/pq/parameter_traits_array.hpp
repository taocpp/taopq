// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_ARRAY_HPP
#define TAO_PQ_PARAMETER_TRAITS_ARRAY_HPP

#include <concepts>
#include <cstddef>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

namespace tao::pq
{
   namespace internal
   {
      // PostgreSQL uses the same scalar type and delimiter for every dimension.
      template< typename T >
      using array_parameter_key = std::decay_t< array_parameter_scalar_t< T > >;

      template< typename T >
      inline constexpr oid array_parameter_oid = [] {
         using traits = parameter_traits< array_parameter_key< T > >;
         if constexpr( requires { typename std::integral_constant< oid, traits::template type< 0 >() >; } ) {
            return builtin_array_type( traits::template type< 0 >() );
         }
         else {
            return oid::invalid;
         }
      }();

      // Use the declared value type for proxies such as vector<bool>::const_reference.
      template< typename T, typename R = std::ranges::range_reference_t< const T > >
      using array_element_type = std::conditional_t< std::is_reference_v< R >, std::remove_reference_t< R >, typename T::value_type >;

      template< typename T >
      concept array_parameter_element = parameter_type_direct< const T& > && ( parameter_traits< std::decay_t< T > >::columns == 1 ) && has_element< parameter_traits< std::decay_t< T > >, 0 >;

      template< typename T >
      concept array_parameter_type = pq::is_array_parameter< T > && array_parameter_element< array_element_type< T > >;

      template< typename T >
      void to_array( std::string& data, T& v )
      {
         using element = std::decay_t< array_element_type< T > >;
         data += '{';
         if( v.empty() ) {
            data += '}';
         }
         else {
            for( auto&& e : v ) {
               if constexpr( pq::is_array_parameter< element > ) {
                  internal::to_array( data, e );
               }
               else if constexpr( std::is_bounded_array_v< array_element_type< T > > ) {
                  parameter_traits< element >( e ).template element< 0 >( data );
               }
               else {
                  parameter_traits< element >( std::as_const( e ) ).template element< 0 >( data );
               }
               data += checked_array_delimiter< array_parameter_key< T > >;
            }
            *data.rbegin() = '}';
         }
      }

   }  // namespace internal

   template< internal::array_parameter_type T >
   struct parameter_traits< T >
      : internal::owned_text_helper
   {
      explicit parameter_traits( const T& v )
      {
         internal::to_array( m_text, v );
      }

      // Adding const to an owning container would also make its character buffers const.
      template< typename U >
         requires( std::same_as< std::remove_reference_t< U >, T > && internal::has_character_buffer< T > )
      explicit parameter_traits( U&& v )
      {
         internal::to_array( m_text, v );
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return internal::array_parameter_oid< T >;
      }
   };

}  // namespace tao::pq

#endif
