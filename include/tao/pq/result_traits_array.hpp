// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_TRAITS_ARRAY_HPP
#define TAO_PQ_RESULT_TRAITS_ARRAY_HPP

#include <concepts>
#include <optional>
#include <stdexcept>
#include <string>

#include <tao/pq/is_array.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq
{
   namespace internal
   {
      template< typename T >
      inline constexpr char array_result_delimiter = checked_array_delimiter< T >;

      template< typename T >
         requires pq::is_array_result< T >
      inline constexpr char array_result_delimiter< T > = array_result_delimiter< typename T::value_type >;

      template< typename T >
      concept array_result_type = pq::is_array_result< T > && result_type_direct< typename T::value_type > && result_traits_self_contained< typename T::value_type >;

      [[nodiscard]] auto parse_quoted( const char*& value ) -> std::string;
      [[nodiscard]] auto parse_unquoted( const char*& value, char delimiter ) -> std::string;

      template< typename T >
      [[nodiscard]] auto convert_array_element( std::string&& input, const bool quoted ) -> T
      {
         if( !quoted && input == "NULL" ) {
            if constexpr( requires { result_traits< T >::null(); } ) {
               return result_traits< T >::null();
            }
            else {
               throw std::invalid_argument( "unexpected NULL value" );
            }
         }
         if constexpr( std::same_as< T, std::string > || std::same_as< T, std::optional< std::string > > ) {
            return input;
         }
         else {
            return result_traits< T >::from( input.c_str() );
         }
      }

      template< typename T >
      [[nodiscard]] auto parse( const char*& value ) -> T
      {
         const bool quoted = *value == '"';
         return convert_array_element< T >( quoted ? parse_quoted( ++value ) : parse_unquoted( value, array_result_delimiter< T > ), quoted );
      }

      template< typename T >
         requires pq::is_array_result< T >
      [[nodiscard]] auto parse( const char*& value ) -> T
      {
         if( *value++ != '{' ) {
            throw std::invalid_argument( "expected '{'" );
         }

         T container;
         if( *value == '}' ) {
            ++value;
            return container;
         }

         while( true ) {
            using value_type = typename T::value_type;
            if constexpr( requires { container.push_back( parse< value_type >( value ) ); } ) {
               container.push_back( parse< value_type >( value ) );
            }
            else {
               container.insert( parse< value_type >( value ) );
            }
            if( *value == '}' ) {
               ++value;
               return container;
            }
            if( *value != array_result_delimiter< T > ) {
               throw std::invalid_argument( "expected array delimiter or '}'" );
            }
            ++value;
         }
      }

   }  // namespace internal

   template< internal::array_result_type T >
   struct result_traits< T >
   {
      static constexpr bool self_contained = true;

      static auto from( const char* value ) -> T
      {
         auto container = internal::parse< T >( value );
         if( *value != '\0' ) {
            throw std::invalid_argument( "unexpected additional data" );
         }
         return container;
      }
   };

}  // namespace tao::pq

#endif
