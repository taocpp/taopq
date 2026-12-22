// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TEXT_TYPE_HPP
#define TAO_PQ_TEXT_TYPE_HPP

#include <concepts>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace tao::pq
{
   // Only the type check decays arrays. Validation uses the original bound and constness.
   // clang-format off
   template< typename T >
   concept text_type = !std::is_volatile_v< std::remove_reference_t< T > > &&
                       !std::is_unbounded_array_v< std::remove_reference_t< T > > &&
                       ( std::same_as< std::decay_t< T >, std::string > ||
                         std::same_as< std::decay_t< T >, std::string_view > ||
                         std::same_as< std::decay_t< T >, const char* > ||
                         std::same_as< std::decay_t< T >, char* > );
   // clang-format on

   namespace internal
   {
      template< text_type T >
         requires( !std::same_as< std::remove_cv_t< T >, std::string_view > )
      [[nodiscard]] constexpr auto checked_c_str( T& value ) -> const char*
      {
         if constexpr( std::is_array_v< T > ) {
            constexpr auto size = std::extent_v< T >;
            const auto* end = std::char_traits< char >::find( value, size, '\0' );
            if( !end ) {
               throw std::invalid_argument( "unterminated text buffer" );
            }
            // Only mutable buffers may have unused capacity after the terminator.
            if( std::is_const_v< T > && end != value + size - 1 ) {
               throw std::invalid_argument( "embedded NUL in text" );
            }
            return value;
         }
         else if constexpr( std::is_pointer_v< T > ) {
            if( !value ) {
               throw std::invalid_argument( "null text pointer" );
            }
            return value;
         }
         else {
            if( value.contains( '\0' ) ) {
               throw std::invalid_argument( "embedded NUL in text" );
            }
            return value.c_str();
         }
      }

      template< text_type T >
      class checked_text
      {
      private:
         const char* m_value;

      public:
         explicit constexpr checked_text( T& value )
            : m_value( checked_c_str( value ) )
         {}

         [[nodiscard]] constexpr auto c_str() const noexcept -> const char*
         {
            return m_value;
         }
      };

      template< text_type T >
         requires std::same_as< std::remove_cv_t< T >, std::string_view >
      class checked_text< T >
      {
      private:
         std::string m_value;

      public:
         explicit checked_text( const std::string_view value )
         {
            if( value.contains( '\0' ) ) {
               throw std::invalid_argument( "embedded NUL in text" );
            }
            m_value.assign( value );
         }

         [[nodiscard]] auto c_str() const noexcept -> const char*
         {
            return m_value.c_str();
         }
      };

   }  // namespace internal

}  // namespace tao::pq

#endif
