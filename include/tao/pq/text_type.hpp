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
      [[nodiscard]] constexpr auto text_error( T& value ) noexcept -> const char*
      {
         if constexpr( std::is_array_v< T > ) {
            constexpr auto size = std::extent_v< T >;
            const auto* end = std::char_traits< char >::find( value, size, '\0' );
            if( !end ) {
               return "unterminated text buffer";
            }
            // Only mutable buffers may have unused capacity after the terminator.
            if( std::is_const_v< T > && end != value + size - 1 ) {
               return "embedded NUL in text";
            }
         }
         else if constexpr( std::is_pointer_v< T > ) {
            if( !value ) {
               return "null text pointer";
            }
         }
         else if( value.contains( '\0' ) ) {
            return "embedded NUL in text";
         }
         return nullptr;
      }

      template< text_type T >
      constexpr void check_text( T& value )
      {
         if( const auto* error = text_error( value ) ) {
            throw std::invalid_argument( error );
         }
      }

      template< text_type T >
      [[nodiscard]] constexpr auto checked_text_view( T& value ) -> std::string_view
      {
         check_text( value );
         return value;
      }

      template< text_type T >
         requires( !std::same_as< std::remove_cv_t< T >, std::string_view > )
      [[nodiscard]] constexpr auto checked_c_str( T& value ) -> const char*
      {
         check_text( value );
         if constexpr( std::same_as< std::remove_cv_t< T >, std::string > ) {
            return value.c_str();
         }
         else {
            return value;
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
            check_text( value );
            return std::string( value );
         }
         else {
            return borrowed_text{ checked_c_str( value ) };
         }
      }

   }  // namespace internal

}  // namespace tao::pq

#endif
