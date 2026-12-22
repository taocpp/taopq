// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_IS_ARRAY_HPP
#define TAO_PQ_IS_ARRAY_HPP

#include <array>
#include <cstddef>
#include <list>
#include <optional>
#include <set>
#include <span>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tao::pq
{
   namespace internal
   {
      template< typename >
      inline constexpr bool is_array = false;

      template< typename... Ts >
      inline constexpr bool is_array< std::list< Ts... > > = true;

      template< typename... Ts >
      inline constexpr bool is_array< std::set< Ts... > > = true;

      template< typename... Ts >
      inline constexpr bool is_array< std::unordered_set< Ts... > > = true;

      template< typename... Ts >
      inline constexpr bool is_array< std::vector< Ts... > > = true;

      template< typename... Ts >
      inline constexpr bool is_array< std::vector< std::byte, Ts... > > = false;

   }  // namespace internal

   template< typename T >
   inline constexpr bool is_array = internal::is_array< T >;

   namespace internal
   {
      template< typename T >
      inline constexpr bool is_array_parameter = pq::is_array< T >;

      template< typename T, std::size_t N >
      inline constexpr bool is_array_parameter< std::span< T, N > > = true;

      template< std::size_t N >
      inline constexpr bool is_array_parameter< std::span< std::byte, N > > = false;

      template< std::size_t N >
      inline constexpr bool is_array_parameter< std::span< const std::byte, N > > = false;

      template< typename T, std::size_t N >
      inline constexpr bool is_array_parameter< std::array< T, N > > = true;

   }  // namespace internal

   template< typename T >
   inline constexpr bool is_array_parameter = internal::is_array_parameter< T >;

   namespace internal
   {
      template< typename T >
      inline constexpr bool is_array_result = pq::is_array< T >;

   }  // namespace internal

   template< typename T >
   inline constexpr bool is_array_result = internal::is_array_result< T >;

   template< typename T >
   inline constexpr char array_delimiter = ',';

   template< typename T >
   inline constexpr char array_delimiter< std::optional< T > > = array_delimiter< std::remove_cv_t< T > >;

   template< typename T >
   inline constexpr char array_delimiter< std::tuple< T > > = array_delimiter< std::decay_t< T > >;

   namespace internal
   {
      [[nodiscard]] constexpr auto is_valid_array_delimiter( const char d ) noexcept -> bool
      {
         // A non-ASCII byte could split a multibyte UTF-8 character.
         return static_cast< unsigned char >( d ) < 0x80 && d != '\0' && d != '{' && d != '}' && d != '"' && d != '\\';
      }

      template< typename T >
      inline constexpr char checked_array_delimiter = [] {
         constexpr char d = pq::array_delimiter< T >;
         static_assert( is_valid_array_delimiter( d ), "expected a non-reserved ASCII array delimiter" );
         return d;
      }();

   }  // namespace internal

}  // namespace tao::pq

#endif
