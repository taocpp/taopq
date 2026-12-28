// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_DIRECT_PARAMETER_TRAITS_HPP
#define TAO_PQ_INTERNAL_DIRECT_PARAMETER_TRAITS_HPP

#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/config.hpp>
#include <tao/pq/internal/integer_type.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   template< oid Type >
   class array_parameter;
}

namespace tao::pq::internal
{
#if TAOPQ_USE_EXPLICIT_TEXT_LENGTHS
   // libpq uses the length for nonzero formats but sends only the low 16 bits (text).
   template< typename Base >
   struct explicit_text_format
      : Base
   {
      using Base::Base;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0x10000;
      }
   };

   template< oid Type = oid::invalid >
   struct explicit_text_parameter
      : char_pointer_helper
   {
   private:
      const int m_length;

      explicit explicit_text_parameter( const checked_text_parameter text ) noexcept
         : char_pointer_helper( text.data ),
           m_length( text.size )
      {}

   public:
      template< text_type T >
      explicit explicit_text_parameter( T&& input )
         : explicit_text_parameter( check_text_parameter( input ) )
      {}

      explicit explicit_text_parameter( const bool v ) noexcept
         : explicit_text_parameter( format_boolean( v ) )
      {}

      explicit explicit_text_parameter( const array_parameter< Type >& input )
         : explicit_text_parameter( checked_text_parameter{ input.m_text.c_str(), checked_parameter_length( input.m_text.size() ) } )
      {}

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return Type;
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto length() const noexcept -> int
      {
         return m_length;
      }
   };

   template< typename Traits >
   struct explicit_owned_text
      : Traits
   {
      using Traits::Traits;

      template< std::size_t I >
      [[nodiscard]] auto length() const -> int
      {
         return checked_parameter_length( this->m_text.size() );
      }
   };

   struct explicit_character
      : parameter_traits< char >
   {
      using parameter_traits< char >::parameter_traits;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 1;
      }
   };

   template< typename T >
   struct explicit_number
      : std::conditional_t< floating_point_type< T >, buffer_helper< floating_point_buffer_size< T > >, buffer_helper<> >
   {
   private:
      int m_length;

   public:
      explicit explicit_number( const T v ) noexcept( !floating_point_type< T > )
      {
         if constexpr( floating_point_type< T > ) {
            m_length = format_floating_point( this->m_buffer, v );
         }
         else if constexpr( std::same_as< T, oid > ) {
            m_length = format_integer( this->m_buffer, std::to_underlying( v ) );
         }
         else {
            m_length = format_integer( this->m_buffer, v );
         }
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return parameter_traits< T >::template type< I >();
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto length() const noexcept -> int
      {
         return m_length;
      }
   };

   struct direct_parameter_selector
   {
      // A user specialization inheriting a built-in trait may override any of its accessors.
      template< typename Traits >
      static constexpr bool owns_text = requires {
         typename Traits::owned_text_traits;
         requires std::same_as< Traits, typename Traits::owned_text_traits >;
         requires std::derived_from< Traits, owned_text_helper >;
      };
   };

   template< typename T >
   struct direct_parameter
   {
      using type = parameter_traits< T >;
   };

   template< typename T >
      requires( text_type< T > || std::same_as< T, bool > )
   struct direct_parameter< T >
   {
      using type = explicit_text_format< explicit_text_parameter<> >;
   };

   template< oid Type >
   struct direct_parameter< array_parameter< Type > >
   {
      using type = explicit_text_format< explicit_text_parameter< Type > >;
   };

   template<>
   struct direct_parameter< char >
   {
      using type = explicit_text_format< explicit_character >;
   };

   template< typename T >
      requires( integer_type< T > || std::same_as< T, oid > || floating_point_type< T > )
   struct direct_parameter< T >
   {
      using type = explicit_text_format< explicit_number< T > >;
   };

   template< typename T >
      requires direct_parameter_selector::owns_text< parameter_traits< T > >
   struct direct_parameter< T >
   {
      using type = explicit_text_format< explicit_owned_text< parameter_traits< T > > >;
   };

   template< typename T >
   using direct_parameter_traits = typename direct_parameter< std::decay_t< T > >::type;
#else
   template< typename T >
   using direct_parameter_traits = parameter_traits< std::decay_t< T > >;
#endif

}  // namespace tao::pq::internal

#endif
