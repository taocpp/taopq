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
      constexpr void check_no_nul( const std::string_view value )
      {
         if( value.contains( '\0' ) ) {
            throw std::invalid_argument( "embedded NUL in text" );
         }
      }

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
            check_no_nul( value );
            return value.c_str();
         }
      }

      struct borrowed_text
      {
         const char* value;

         [[nodiscard]] constexpr auto c_str() const noexcept -> const char*
         {
            return value;
         }
      };

      template< text_type T >
      [[nodiscard]] constexpr auto checked_text( T& value )
      {
         if constexpr( std::same_as< std::remove_cv_t< T >, std::string_view > ) {
            check_no_nul( value );
            return std::string( value );
         }
         else {
            return borrowed_text{ checked_c_str( value ) };
         }
      }

   }  // namespace internal

}  // namespace tao::pq

#endif
