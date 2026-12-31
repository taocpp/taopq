// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/parameter_traits.hpp>

#include <cfloat>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <locale>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

#include <tao/pq/exception.hpp>

namespace tao::pq::internal
{
   namespace
   {
      void append_escaped( std::string& buffer, const std::string_view data, const auto needs_escape )
      {
         std::size_t begin = 0;
         for( std::size_t i = 0; i < data.size(); ++i ) {
            if( needs_escape( data[ i ] ) ) {
               buffer += data.substr( begin, i - begin );
               buffer += '\\';
               begin = i;
            }
         }
         buffer += data.substr( begin );
      }

   }  // namespace

   auto encode_bytea( const binary_view bytes ) -> std::string
   {
      std::string result;
      result.resize_and_overwrite( checked_bytea_length( bytes.size() ), [ bytes ]( char* buffer, std::size_t size ) noexcept {
         constexpr char hex[] = "0123456789abcdef";
         *buffer++ = '\\';
         *buffer++ = 'x';
         for( const auto c : bytes ) {
            const auto byte = std::to_integer< unsigned char >( c );
            *buffer++ = hex[ byte >> 4 ];
            *buffer++ = hex[ byte & 15 ];
         }
         return size;
      } );
      return result;
   }

   template< typename T >
   auto format_floating_point( const std::span< char > buffer, const T value ) -> int
   {
      if( buffer.empty() ) {
         throw error( "empty floating-point parameter buffer" );
      }
      const auto store = [ buffer ]( const std::string_view text ) {
         if( text.empty() || ( text.size() >= buffer.size() ) ) {
            throw error( "floating-point formatting failed" );
         }
         text.copy( buffer.data(), text.size() );
         buffer[ text.size() ] = '\0';
         return static_cast< int >( text.size() );
      };

      if( !std::isfinite( value ) ) {
         return store( std::isnan( value ) ? "NAN" : ( ( value < 0 ) ? "-INF" : "INF" ) );
      }

      constexpr auto precision = std::numeric_limits< T >::max_digits10;
      auto* const first = buffer.data();
      auto* const last = first + buffer.size() - 1;
#if defined( _LIBCPP_VERSION ) && ( ( LDBL_MANT_DIG != DBL_MANT_DIG ) || ( LDBL_MAX_EXP != DBL_MAX_EXP ) || ( LDBL_MIN_EXP != DBL_MIN_EXP ) )
      // libc++ implements long double to_chars by converting to double.
      constexpr bool narrows = std::same_as< T, long double >;
#else
      constexpr bool narrows = false;
#endif
      if constexpr( !narrows && requires { std::to_chars( first, last, value, std::chars_format::general, precision ); } ) {
         const auto [ ptr, ec ] = std::to_chars( first, last, value, std::chars_format::general, precision );
         if( ec != std::errc() ) {
            throw error( "floating-point formatting failed" );
         }
         *ptr = '\0';
         return static_cast< int >( ptr - first );
      }
      else {
         std::ostringstream stream;
         stream.imbue( std::locale::classic() );
         stream.precision( precision );
         if( !( stream << value ) ) {
            throw error( "floating-point formatting failed" );
         }
         return store( stream.str() );
      }
   }

   template int format_floating_point( std::span< char >, float );
   template int format_floating_point( std::span< char >, double );
   template int format_floating_point( std::span< char >, long double );

   void array_append( std::string& buffer, const std::string_view data )
   {
      // Quoting preserves whitespace and distinguishes every spelling of "NULL" from SQL NULL.
      buffer += '"';
      append_escaped( buffer, data, []( const char c ) { return ( c == '\\' ) || ( c == '"' ); } );
      buffer += '"';
   }

   void table_writer_append( std::string& buffer, const std::string_view data )
   {
      append_escaped( buffer, data, []( const char c ) {
         return ( c == '\b' ) || ( c == '\f' ) || ( c == '\n' ) || ( c == '\r' ) || ( c == '\t' ) || ( c == '\v' ) || ( c == '\\' );
      } );
   }

}  // namespace tao::pq::internal
