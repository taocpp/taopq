// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_TRAITS_ARRAY_HPP
#define TAO_PQ_RESULT_TRAITS_ARRAY_HPP

#include <concepts>
#include <cstddef>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/conversion.hpp>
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

      // Test insertion with a prvalue so a container can consume an immovable element by value.
      template< typename T >
      concept array_push_back = requires( T& container, const char* value ) {
         container.push_back( result_traits< typename T::value_type >::from( value ) );
      };

      // The decoded text is local to parse(), so each element must be self-contained.
      // clang-format off
      template< typename T >
      concept array_result_type = pq::is_array_result< T > &&
                                  result_type_direct< typename T::value_type > &&
                                  result_traits_self_contained< typename T::value_type > &&
                                  transferable_result_element< T > &&
                                  std::is_default_constructible_v< T > && std::is_convertible_v< T&&, T > &&
                                  ( array_push_back< T > || requires( T& container, const char* value ) {
                                     container.insert( result_traits< typename T::value_type >::from( value ) );
                                  } );
      // clang-format on

      struct array_element
      {
         std::string text;
         bool quoted_or_escaped;
      };

      [[nodiscard]] auto parse_array_element( const char*& value, char delimiter ) -> array_element;
      [[nodiscard]] auto parse_array_extent( const char*& value ) -> std::size_t;

      template< typename T >
      struct array_shape
      {
         static void parse_dimensions( const char*& value )
         {
            if( *value != '=' ) {
               throw conversion_failure( "expected '=' after array dimensions" );
            }
            ++value;
         }
      };

      template< typename T >
         requires pq::is_array_result< T >
      struct array_shape< T >
      {
         std::size_t extent = 0;
         // Sharing the shape across siblings catches ragged arrays even without explicit dimensions.
         array_shape< typename T::value_type > child;

         void parse_dimensions( const char*& value )
         {
            extent = parse_array_extent( value );
            child.parse_dimensions( value );
         }
      };

      template< typename T >
      [[nodiscard]] auto convert_array_element( std::string&& input, const bool quoted_or_escaped ) -> T
      {
         if( !quoted_or_escaped && ( input == "NULL" ) ) {
            if constexpr( requires { result_traits< T >::null(); } ) {
               return result_traits< T >::null();
            }
            else {
               throw conversion_failure( "unexpected NULL value" );
            }
         }
         // Only the built-in optional conversion can be replaced by moving the text.
         constexpr bool builtin_optional_string = std::same_as< T, std::optional< std::string > > && uses_builtin_result< T >;
         if constexpr( std::same_as< T, std::string > || builtin_optional_string ) {
            return input;
         }
         else {
            return result_parser::convert< T >( { input.c_str() } );
         }
      }

      template< typename T >
      [[nodiscard]] auto parse( const char*& value, array_shape< T >& /*unused*/ ) -> T
      {
         auto element = parse_array_element( value, array_result_delimiter< T > );
         return convert_array_element< T >( std::move( element.text ), element.quoted_or_escaped );
      }

      template< typename T >
         requires pq::is_array_result< T >
      [[nodiscard]] auto parse( const char*& value, array_shape< T >& shape ) -> T
      {
         if( *value != '{' ) {
            throw conversion_failure( "expected '{' at start of array" );
         }
         ++value;

         T container;
         // Count input elements before insertion can discard duplicates in a set.
         std::size_t count = 0;
         while( true ) {
            try {
               if( ( *value == '}' ) || (*value == array_result_delimiter< T >)) {
                  throw conversion_failure( "missing array element" );
               }
               if constexpr( array_push_back< T > ) {
                  container.push_back( parse( value, shape.child ) );
               }
               else {
                  container.insert( parse( value, shape.child ) );
               }
            }
            catch( conversion_failure& e ) {
               e.diagnostics.array_indices.push_back( count );
               throw;
            }
            ++count;
            if( *value == '}' ) {
               ++value;
               if( ( shape.extent != 0 ) && ( shape.extent != count ) ) {
                  throw conversion_failure( "inconsistent array dimensions" );
               }
               shape.extent = count;
               return container;
            }
            if( *value != array_result_delimiter< T > ) {
               throw conversion_failure( "expected array delimiter or '}'" );
            }
            ++value;
         }
      }

   }  // namespace internal

   template< internal::array_result_type T >
   struct result_traits< T >
      : internal::builtin_result< T >
   {
      static constexpr bool self_contained = true;

      static auto from( const char* value ) -> T
      {
         return internal::builtin_result< T >::from( value );
      }

   private:
      friend struct internal::result_parser;

      static auto parse( const char* value ) -> T
      {
         // Only the entire array can be empty, regardless of the requested rank.
         if( ( value[ 0 ] == '{' ) && ( value[ 1 ] == '}' ) && ( value[ 2 ] == '\0' ) ) {
            return T();
         }
         return parse_nonempty( value );
      }

      // Mixing the empty return with the named container prevents NRVO on
      // GCC 16 and can copy every element of a copy-only container.
      static auto parse_nonempty( const char* value ) -> T
      {
         internal::array_shape< T > shape;
         if( *value == '[' ) {
            shape.parse_dimensions( value );
         }
         auto container = internal::parse< T >( value, shape );
         if( *value != '\0' ) {
            throw internal::conversion_failure( "unexpected data after array" );
         }
         return container;
      }
   };

}  // namespace tao::pq

#endif
