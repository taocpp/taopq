// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_LARGE_OBJECT_HPP
#define TAO_PQ_LARGE_OBJECT_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ios>
#include <iterator>
#include <memory>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>

#include <tao/pq/binary.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   class connection;
   class transaction;

   namespace internal
   {
      template< typename T >
      concept writable_byte = std::same_as< T, std::byte > || std::same_as< T, char > || std::same_as< T, signed char > || std::same_as< T, unsigned char > || std::same_as< T, char8_t >;

   }  // namespace internal

   class large_object final
   {
   private:
      std::shared_ptr< transaction > m_transaction;
      int m_fd;

      [[nodiscard]] static auto checked_connection( const std::shared_ptr< transaction >& tr ) -> connection&;
      [[nodiscard]] auto checked_connection() const -> connection&;
      static void check_read_result( const connection& conn, int result );

      template< typename T >
      static consteval auto is_write_buffer() -> bool
      {
         return requires( large_object& object, T& buffer ) {
            { std::data( buffer ) } -> std::convertible_to< const void* >;
            object.write( std::data( buffer ), std::size( buffer ) );
         };
      }

      [[nodiscard]] static auto import_file_impl( const std::shared_ptr< transaction >& transaction, const char* filename, const oid desired_id ) -> oid;
      static void export_file_impl( const std::shared_ptr< transaction >& transaction, const oid id, const char* filename );

   public:
      [[nodiscard]] static auto create( const std::shared_ptr< transaction >& transaction, const oid desired_id = oid::invalid ) -> oid;

      static void remove( const std::shared_ptr< transaction >& transaction, const oid id );

      template< text_type T >
      [[nodiscard]] static auto import_file( const std::shared_ptr< transaction >& transaction, T&& filename, const oid desired_id = oid::invalid ) -> oid
      {
         const auto path = internal::checked_text( filename );
         return import_file_impl( transaction, path.c_str(), desired_id );
      }

      template< text_type T >
      static void export_file( const std::shared_ptr< transaction >& transaction, const oid id, T&& filename )
      {
         const auto path = internal::checked_text( filename );
         export_file_impl( transaction, id, path.c_str() );
      }

      large_object( const std::shared_ptr< transaction >& transaction, const oid id, const std::ios_base::openmode m );

      large_object( const large_object& ) = delete;
      large_object( large_object&& ) noexcept = default;

      ~large_object();

      void operator=( const large_object& ) = delete;
      auto operator=( large_object&& rhs ) noexcept( false ) -> large_object&;

      [[nodiscard]] auto is_open() const noexcept -> bool;
      void close();

      [[nodiscard]] auto read( char* data, const std::size_t size ) -> std::size_t;
      void write( const char* data, const std::size_t size );

      [[nodiscard]] auto read( std::nullptr_t, const std::size_t size ) -> std::size_t
      {
         return read( static_cast< char* >( nullptr ), size );
      }

      void write( std::nullptr_t, const std::size_t size )
      {
         write( static_cast< const char* >( nullptr ), size );
      }

      template< internal::writable_byte T >
      [[nodiscard]] auto read( T* data, const std::size_t size ) -> std::size_t
      {
         return read( reinterpret_cast< char* >( data ), size );
      }

      [[nodiscard]] auto read( const std::span< std::byte > data ) -> std::size_t
      {
         return read( data.data(), data.size() );
      }

      template< internal::binary_range R >
         requires std::ranges::borrowed_range< R > && internal::writable_byte< std::remove_reference_t< std::ranges::range_reference_t< R > > >
      [[nodiscard]] auto read( R&& data ) -> std::size_t
      {
         return read( std::ranges::data( data ), std::ranges::size( data ) );
      }

      void write( const std::byte* data, const std::size_t size )
      {
         write( reinterpret_cast< const char* >( data ), size );
      }

      template< typename T = binary >
      [[nodiscard]] auto read( const std::size_t size ) -> T = delete;

      void write( std::nullptr_t )
      {
         throw std::invalid_argument( "null text pointer" );
      }

      template< internal::binary_element T >
      void write( const T* data, const std::size_t size )
      {
         // Validate the byte count before forming a view over the caller's buffer.
         write( reinterpret_cast< const char* >( data ), size );
      }

      template< typename T >
         requires( text_type< T > || is_write_buffer< T >() || internal::binary_range< T > )
      void write( T&& data )
      {
         if constexpr( text_type< T > && std::is_pointer_v< std::decay_t< T > > ) {
            const auto* text = internal::checked_c_str( data );
            write( text, std::strlen( text ) );
         }
         else if constexpr( is_write_buffer< T >() ) {
            write( std::data( data ), std::size( data ) );
         }
         else {
            write( std::ranges::data( data ), std::ranges::size( data ) );
         }
      }

      void resize( const std::int64_t size );

      auto seek( const std::int64_t offset, const std::ios_base::seekdir whence ) -> std::int64_t;
      [[nodiscard]] auto tell() const -> std::int64_t;
   };

   template<>
   [[nodiscard]] auto large_object::read< std::string >( const std::size_t size ) -> std::string;

   template<>
   [[nodiscard]] auto large_object::read< binary >( const std::size_t size ) -> binary;

}  // namespace tao::pq

#endif
