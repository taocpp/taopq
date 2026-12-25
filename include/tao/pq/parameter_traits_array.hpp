// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_ARRAY_HPP
#define TAO_PQ_PARAMETER_TRAITS_ARRAY_HPP

#include <cstddef>
#include <string>
#include <type_traits>

#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

namespace tao::pq
{
   namespace internal
   {
      template< typename T >
      inline constexpr char array_parameter_delimiter = checked_array_delimiter< T >;

      template< typename T >
         requires pq::is_array_parameter< T >
      inline constexpr char array_parameter_delimiter< T > = array_parameter_delimiter< typename T::value_type >;

      template< typename T >
      inline constexpr oid array_parameter_oid = [] {
         using traits = parameter_traits< T >;
         if constexpr( requires { typename std::integral_constant< oid, traits::template type< 0 >() >; } ) {
            return builtin_array_type( traits::template type< 0 >() );
         }
         else {
            return oid::invalid;
         }
      }();

      // PostgreSQL uses the same array type for every dimension.
      template< typename T >
         requires pq::is_array_parameter< T >
      inline constexpr oid array_parameter_oid< T > = array_parameter_oid< typename T::value_type >;

      template< typename T >
      concept array_parameter_type = pq::is_array_parameter< T > && parameter_type_direct< const typename T::value_type& > && ( parameter_traits< typename T::value_type >::columns == 1 );

      template< typename T >
      void to_array( std::string& data, const T& v )
      {
         parameter_traits< T >( v ).template element< 0 >( data );
      }

      template< typename T >
         requires pq::is_array_parameter< T >
      void to_array( std::string& data, const T& v )
      {
         data += '{';
         if( v.empty() ) {
            data += '}';
         }
         else {
            for( const auto& e : v ) {
               internal::to_array( data, e );
               data += array_parameter_delimiter< T >;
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

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return internal::array_parameter_oid< T >;
      }
   };

}  // namespace tao::pq

#endif
