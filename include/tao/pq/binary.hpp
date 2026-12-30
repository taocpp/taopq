// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_BINARY_HPP
#define TAO_PQ_BINARY_HPP

#include <cstddef>
#include <ranges>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace tao::pq
{
   using binary = std::vector< std::byte >;
   using binary_view = std::span< const std::byte >;

   namespace internal
   {
      template< typename T >
      concept binary_element = std::is_object_v< T > && !std::is_volatile_v< T > && ( sizeof( T ) == 1 );

      template< typename R >
      concept binary_range = std::ranges::contiguous_range< R > && std::ranges::sized_range< R > && binary_element< std::remove_reference_t< std::ranges::range_reference_t< R > > >;

   }  // namespace internal

   template< internal::binary_element T >
   [[nodiscard]] auto to_binary_view( const T* data, const std::size_t size ) -> binary_view
   {
      if( !data ) {
         if( size != 0 ) {
            throw std::invalid_argument( "null binary buffer" );
         }
         return {};
      }
      return std::as_bytes( std::span( data, size ) );
   }

   [[nodiscard]] inline auto to_binary_view( std::nullptr_t, const std::size_t size ) -> binary_view
   {
      return pq::to_binary_view( static_cast< const std::byte* >( nullptr ), size );
   }

   template< internal::binary_range R >
      requires std::ranges::borrowed_range< R >
   [[nodiscard]] auto to_binary_view( R&& value ) -> binary_view
   {
      return pq::to_binary_view( std::ranges::data( value ), std::ranges::size( value ) );
   }

   template< internal::binary_element T >
   [[nodiscard]] auto to_binary( const T* data, const std::size_t size ) -> binary
   {
      const auto view = pq::to_binary_view( data, size );
      if( view.empty() ) {
         return {};
      }
      return { view.begin(), view.end() };
   }

   [[nodiscard]] inline auto to_binary( std::nullptr_t, const std::size_t size ) -> binary
   {
      return pq::to_binary( static_cast< const std::byte* >( nullptr ), size );
   }

   template< internal::binary_range R >
   [[nodiscard]] auto to_binary( R&& value ) -> binary
   {
      return pq::to_binary( std::ranges::data( value ), std::ranges::size( value ) );
   }

}  // namespace tao::pq

#endif
