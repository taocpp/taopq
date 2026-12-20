// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits.hpp>

#include <cstddef>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>

#include <tao/pq/binary.hpp>
#include <tao/pq/internal/resize_uninitialized.hpp>
#include <tao/pq/internal/strtox.hpp>

namespace tao::pq
{
   namespace
   {
      [[nodiscard]] auto unhex( const char c ) -> int
      {
         if( ( c >= '0' ) && ( c <= '9' ) ) {
            return c - '0';
         }
         if( ( c >= 'a' ) && ( c <= 'f' ) ) {
            return c - 'a' + 10;
         }
         throw std::invalid_argument( "unhex failed" );
      }

      [[nodiscard]] auto unescape_bytea( const char* value ) -> binary
      {
         if( ( value[ 0 ] != '\\' ) || ( value[ 1 ] != 'x' ) ) {
            throw std::invalid_argument( std::format( "unescape BYTEA failed: {}", value ) );
         }

         const auto input = std::strlen( value );
         if( input % 2 == 1 ) {
            throw std::invalid_argument( std::format( "unescape BYTEA failed: {}", value ) );
         }

         const auto size = ( input / 2 ) - 1;

         binary nrv;
         internal::resize_uninitialized( nrv, size );

         for( std::size_t pos = 0; pos < size; ++pos ) {
            const auto high = unhex( value[ 2 + ( 2 * pos ) ] );
            const auto low = unhex( value[ 2 + ( 2 * pos ) + 1 ] );
            nrv[ pos ] = static_cast< std::byte >( ( high << 4 ) | low );
         }
         return nrv;
      }

   }  // namespace

   auto result_traits< bool >::from( const char* value ) -> bool
   {
      if( ( value[ 0 ] != '\0' ) && ( value[ 1 ] == '\0' ) ) {
         if( value[ 0 ] == 't' ) {
            return true;
         }
         if( value[ 0 ] == 'f' ) {
            return false;
         }
      }
      throw std::runtime_error( std::format( "invalid value in tao::pq::result_traits<bool> for input: {}", value ) );
   }

   auto result_traits< char >::from( const char* value ) -> char
   {
      if( ( value[ 0 ] == '\0' ) || ( value[ 1 ] != '\0' ) ) {
         throw std::runtime_error( std::format( "invalid value in tao::pq::result_traits<char> for input: {}", value ) );
      }
      return value[ 0 ];
   }

   auto result_traits< float >::from( const char* value ) -> float
   {
      return internal::strtof( value );
   }

   auto result_traits< double >::from( const char* value ) -> double
   {
      return internal::strtod( value );
   }

   auto result_traits< long double >::from( const char* value ) -> long double
   {
      return internal::strtold( value );
   }

   auto result_traits< binary >::from( const char* value ) -> binary
   {
      return unescape_bytea( value );
   }

}  // namespace tao::pq
