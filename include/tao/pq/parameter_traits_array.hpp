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

      // MSVC 19.44 misses constant metadata when the requirement is inside a variable template's lambda.
      template< typename Traits >
      concept has_constant_element_type = requires { typename std::integral_constant< oid, Traits::template type< 0 >() >; };

      template< typename T >
      inline constexpr oid array_parameter_oid = [] {
         using traits = parameter_traits< array_parameter_key< T > >;
         if constexpr( has_constant_element_type< traits > ) {
            return builtin_array_type( traits::template type< 0 >() );
         }
         else {
            return oid::invalid;
         }
      }();

      // Preserve array bounds and cv-qualifiers for references. Use value_type for values and proxies.
      template< typename T, typename R = std::ranges::range_reference_t< const T > >
      using array_element_type = std::conditional_t< std::is_reference_v< R >, std::remove_reference_t< R >, typename T::value_type >;

      template< typename T >
      concept array_parameter_element = parameter_type_direct< const T& > && ( parameter_traits< std::decay_t< T > >::columns == 1 ) && has_element< parameter_traits< std::decay_t< T > >, 0 >;

      template< typename T >
      concept array_parameter_type = pq::is_array_parameter< T > && array_parameter_element< array_element_type< T > >;

      // An explicit range can yield values, references (including bounded
      // character buffers), or proxies convertible to its declared value type.
      template< typename R >
      using array_reference = std::remove_reference_t< std::ranges::range_reference_t< R > >;

      // clang-format off
      template< typename R >
      concept array_range = std::ranges::input_range< R > &&
                            ( array_parameter_element< array_reference< R > > ||
                              ( !std::is_reference_v< std::ranges::range_reference_t< R > > &&
                                std::convertible_to< std::ranges::range_reference_t< R >, std::ranges::range_value_t< R > > &&
                                array_parameter_element< std::ranges::range_value_t< R > > ) );
      // clang-format on

      // Match has_element's const lvalue and keep any temporaries borrowed
      // by the traits alive until serialization finishes.
      template< typename Traits >
      void serialize_array_element( std::string& data, const Traits& traits )
      {
         traits.template element< 0 >( data );
      }

      template< typename Element, bool Explicit = false, typename R >
      void to_array( std::string& data, R& range )
      {
         using element = std::decay_t< Element >;
         using reference = std::ranges::range_reference_t< R >;
         // as_array() can select a proxy's own traits. Preserve the declared
         // buffer type when iteration adds const to a character array.
         constexpr bool use_container = !Explicit || ( std::is_bounded_array_v< Element > && pq::is_array_parameter< std::remove_cv_t< R > > );
         using key = array_parameter_key< std::conditional_t< use_container, R, Element > >;
         const auto append = [ & ]( auto&& value ) {
            if constexpr( pq::is_array_parameter< element > ) {
               internal::to_array< array_element_type< element > >( data, value );
            }
            else if constexpr( std::is_bounded_array_v< Element > || has_character_buffer< element > ) {
               internal::serialize_array_element( data, parameter_traits< element >( value ) );
            }
            else {
               internal::serialize_array_element( data, parameter_traits< element >( std::as_const( value ) ) );
            }
         };

         data += '{';
         auto it = std::ranges::begin( range );
         const auto end = std::ranges::end( range );
         if( it == end ) {
            data += '}';
            return;
         }
         do {
            // Traits may require the exact element type even when a proxy converts implicitly.
            if constexpr( !std::is_reference_v< reference > && !std::same_as< std::decay_t< reference >, element > ) {
               append( static_cast< Element >( *it ) );
            }
            else {
               append( *it );
            }
            data += checked_array_delimiter< key >;
            static_cast< void >( checked_parameter_length( data.size() ) );
         } while( ++it != end );
         data.back() = '}';
      }

   }  // namespace internal

   template< internal::array_range R >
   [[nodiscard]] auto as_array( R&& range );

   namespace internal
   {
      template< oid Type >
      class array_parameter final
      {
         template< array_range R >
         friend auto pq::as_array( R&& range );

         friend struct pq::parameter_traits< array_parameter >;
         friend struct explicit_text_parameter< Type >;

         std::string m_text;

         explicit array_parameter( std::string&& text ) noexcept
            : m_text( std::move( text ) )
         {}
      };

   }  // namespace internal

   template< internal::array_range R >
   [[nodiscard]] auto as_array( R&& range )
   {
      using reference = internal::array_reference< R >;
      using element = std::conditional_t< internal::array_parameter_element< reference >, reference, std::ranges::range_value_t< R > >;
      std::string text;
      internal::to_array< element, true >( text, range );
      return internal::array_parameter< internal::array_parameter_oid< element > >( std::move( text ) );
   }

   template< oid Type >
   struct parameter_traits< internal::array_parameter< Type > >
      : internal::char_pointer_helper
   {
      explicit parameter_traits( const internal::array_parameter< Type >& value ) noexcept
         : internal::char_pointer_helper( value.m_text.c_str() )
      {}

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return Type;
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         internal::table_writer_append( data, m_p );
      }
   };

   template< internal::array_parameter_type T >
   struct parameter_traits< T >
      : internal::owned_text_helper
   {
      explicit parameter_traits( const T& v )
      {
         internal::to_array< internal::array_element_type< T > >( m_text, v );
      }

      // Adding const to an owning container would also make its character buffers const.
      template< typename U >
         requires( std::same_as< std::remove_reference_t< U >, T > && internal::has_character_buffer< T > )
      explicit parameter_traits( U&& v )
      {
         internal::to_array< internal::array_element_type< T > >( m_text, v );
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return internal::array_parameter_oid< T >;
      }

   private:
      friend struct internal::direct_parameter_selector;
      using owned_text_traits = parameter_traits;
   };

}  // namespace tao::pq

#endif
