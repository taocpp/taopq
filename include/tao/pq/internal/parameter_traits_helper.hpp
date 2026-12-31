// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_PARAMETER_TRAITS_HELPER_HPP
#define TAO_PQ_INTERNAL_PARAMETER_TRAITS_HELPER_HPP

#include <cassert>
#include <charconv>
#include <cstddef>
#include <format>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <tao/pq/internal/integer_type.hpp>
#include <tao/pq/oid.hpp>

namespace tao::pq::internal
{
   [[nodiscard]] constexpr auto checked_parameter_length( const std::size_t size ) -> int
   {
      if( !std::in_range< int >( size ) ) {
         throw std::length_error( std::format( "parameter size of {} bytes exceeds the limit of {} bytes", size, std::numeric_limits< int >::max() ) );
      }
      return static_cast< int >( size );
   }

   [[nodiscard]] constexpr auto checked_bytea_length( const std::size_t size ) -> std::size_t
   {
      constexpr auto limit = ( std::numeric_limits< int >::max() - 2 ) / 2;
      if( size > limit ) {
         throw std::length_error( std::format( "bytea input of {} bytes exceeds the limit of {} bytes for hexadecimal encoding", size, limit ) );
      }
      return 2 + 2 * size;
   }

   inline void validate_parameter_lengths( const std::size_t count, const char* const values[], const int lengths[], const int formats[], const std::size_t offset = 0 )
   {
      for( std::size_t i = offset; i < count; ++i ) {
         if( ( lengths[ i ] < 0 ) && ( formats[ i ] != 0 ) && ( values[ i ] != nullptr ) ) {
            throw std::length_error( std::format( "binary parameter ${} has negative length {}", i + 1, lengths[ i ] ) );
         }
      }
   }

   void array_append( std::string& buffer, std::string_view data );

   void table_writer_append( std::string& buffer, std::string_view data );

   struct owned_text_helper
   {
   protected:
      std::string m_text;

      owned_text_helper() = default;

      explicit owned_text_helper( std::string text ) noexcept
         : m_text( std::move( text ) )
      {}

   public:
      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = true;

      template< std::size_t I >
      [[nodiscard]] auto value() const noexcept -> const char*
      {
         return m_text.c_str();
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      void element( std::string& data ) const
      {
         internal::array_append( data, m_text );
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         internal::table_writer_append( data, m_text );
      }
   };

   struct char_pointer_helper
   {
   protected:
      const char* const m_p;

   public:
      explicit char_pointer_helper( const char* p ) noexcept
         : m_p( p )
      {}

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = false;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::invalid;
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto value() const noexcept -> const char*
      {
         return m_p;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0;
      }
   };

   template< std::size_t Size = 32 >
   struct buffer_helper
   {
   protected:
      // Copies and moves include the unused tail of the buffer.
      char m_buffer[ Size ]{};

   public:
      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = true;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::invalid;
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto value() const noexcept -> const char*
      {
         return m_buffer;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      constexpr void element( std::string& data ) const
      {
         data += m_buffer;
      }

      template< std::size_t I >
      constexpr void copy_to( std::string& data ) const
      {
         data += m_buffer;
      }
   };

   template< integer_type T, std::size_t Size >
   constexpr auto format_integer( char ( &buffer )[ Size ], const T v ) noexcept -> int
   {
      // Allow one more digit than digits10, a possible minus sign and the terminator.
      static_assert( ( std::numeric_limits< T >::digits10 + 3 ) <= sizeof( buffer ) );
      const auto [ ptr, ec ] = std::to_chars( std::begin( buffer ), std::end( buffer ) - 1, v );
      assert( ec == std::errc() );
      *ptr = '\0';
      return static_cast< int >( ptr - buffer );
   }

   struct to_chars_helper
      : buffer_helper<>
   {
      template< integer_type T >
      explicit constexpr to_chars_helper( const T v ) noexcept
      {
         format_integer( m_buffer, v );
      }
   };

}  // namespace tao::pq::internal

#endif
