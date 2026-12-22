// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_ZSV_HPP
#define TAO_PQ_INTERNAL_ZSV_HPP

#include <concepts>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>

namespace tao::pq::internal
{
   // zero-terminated string view
   struct zsv
   {
      const char* value;

      zsv( std::nullptr_t ) = delete;

      // Preserve array bounds instead of letting the pointer overload win for literals.
      template< typename T >
         requires( std::same_as< T, const char* > || std::same_as< T, char* > )
      constexpr zsv( const T& v )
         : value( v )
      {
         if( !value ) {
            throw std::invalid_argument( "null text pointer" );
         }
      }

      template< std::size_t N >
      constexpr zsv( const char ( &v )[ N ] )
         : value( v )
      {
         if( std::char_traits< char >::find( v, N, '\0' ) != v + N - 1 ) {
            throw std::invalid_argument( "expected exactly one trailing NUL in text" );
         }
      }

      // A mutable buffer may have unused capacity after its terminator.
      template< std::size_t N >
      constexpr zsv( char ( &v )[ N ] )
         : value( v )
      {
         if( !std::char_traits< char >::find( v, N, '\0' ) ) {
            throw std::invalid_argument( "unterminated text buffer" );
         }
      }

      zsv( const std::string& v )
         : value( v.c_str() )
      {
         if( v.contains( '\0' ) ) {
            throw std::invalid_argument( "embedded NUL in text" );
         }
      }

      constexpr operator const char*() const noexcept
      {
         return value;
      }

      constexpr operator std::string_view() const noexcept
      {
         return value;
      }
   };

}  // namespace tao::pq::internal

#endif
