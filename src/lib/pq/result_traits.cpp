// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <climits>
#include <cstddef>
#include <cstring>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <tao/pq/binary.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/conversion.hpp>

namespace tao::pq::internal
{
   namespace
   {
      [[nodiscard]] auto diagnostic_text( const std::string_view text ) -> std::string
      {
         std::string result = "'";
         for( const unsigned char c : text ) {
            if( ( c < 0x20 ) || ( c == 0x7f ) ) {
               result += std::format( "\\x{:02x}", c );
            }
            else {
               if( ( c == '\'' ) || ( c == '\\' ) ) {
                  result += '\\';
               }
               result += static_cast< char >( c );
            }
         }
         result += '\'';
         return result;
      }

   }  // namespace

   void conversion_failure::raise()
   {
      std::string text;
      if( diagnostics.row ) {
         assert( diagnostics.column && diagnostics.column_name );
         text = std::format( "row {}, column {} ({}): ", *diagnostics.row, *diagnostics.column, diagnostic_text( *diagnostics.column_name ) );
      }
      else if( diagnostics.column ) {
         text = std::format( "COPY column {}: ", *diagnostics.column );
      }
      if( !diagnostics.array_indices.empty() ) {
         // Unwinding visits the innermost element first.
         std::ranges::reverse( diagnostics.array_indices );
         text += "array element ";
         for( const auto index : diagnostics.array_indices ) {
            std::format_to( std::back_inserter( text ), "[{}]", index );
         }
         text += ": ";
      }
      text += message;
      conversion_error error( text, location );
      error.diagnostics = std::move( diagnostics );
      throw error;  // NOLINT(misc-throw-by-value-catch-by-reference)
   }

   auto value_message( const std::string_view target, const std::string_view reason, const std::string_view input ) -> std::string
   {
      std::size_t limit = 64;
      if( input.size() > limit ) {
         // End the preview before the first byte of a split UTF-8 character.
         while( ( limit > 0 ) && ( ( static_cast< unsigned char >( input[ limit ] ) & 0xc0 ) == 0x80 ) ) {
            --limit;
         }
      }
      return std::format( "cannot convert {}{} to {}: {}", diagnostic_text( input.substr( 0, limit ) ), ( input.size() > limit ) ? "..." : "", target, reason );
   }

   auto number_message( const std::string_view target, const std::string_view input, const std::errc error ) -> std::string
   {
      if( error == std::errc::result_out_of_range ) {
         return value_message( target, "number out of range", input );
      }
      return value_message( target, ( error == std::errc() ) ? "trailing characters" : "invalid number", input );
   }

}  // namespace tao::pq::internal

namespace tao::pq
{
   namespace
   {
      [[nodiscard]] auto unhex( const char c ) -> int
      {
         static constexpr auto table = [] {
            std::array< signed char, UCHAR_MAX + 1 > values;
            values.fill( -1 );
            signed char value = 0;
            for( const char digit : std::string_view( "0123456789abcdef" ) ) {
               values[ static_cast< unsigned char >( digit ) ] = value++;
            }
            return values;
         }();
         const auto value = table[ static_cast< unsigned char >( c ) ];
         if( value < 0 ) {
            throw internal::conversion_failure( "cannot convert to tao::pq::binary: invalid hexadecimal BYTEA digit" );
         }
         return value;
      }

   }  // namespace

   auto result_traits< binary >::parse( const char* value ) -> binary
   {
      if( ( value[ 0 ] != '\\' ) || ( value[ 1 ] != 'x' ) ) {
         throw internal::conversion_failure( "cannot convert to tao::pq::binary: expected BYTEA prefix '\\x'" );
      }

      const auto input = std::strlen( value );
      if( ( input % 2 ) == 1 ) {
         throw internal::conversion_failure( "cannot convert to tao::pq::binary: odd number of hexadecimal BYTEA digits" );
      }

      const auto size = ( input / 2 ) - 1;

      binary nrv;
      nrv.reserve( size );

      for( std::size_t pos = 0; pos < size; ++pos ) {
         const auto high = unhex( value[ 2 + ( 2 * pos ) ] );
         const auto low = unhex( value[ 2 + ( 2 * pos ) + 1 ] );
         nrv.push_back( static_cast< std::byte >( ( high << 4 ) | low ) );
      }
      return nrv;
   }

   auto result_traits< bool >::parse( const char* value ) -> bool
   {
      if( ( value[ 0 ] != '\0' ) && ( value[ 1 ] == '\0' ) ) {
         if( value[ 0 ] == 't' ) {
            return true;
         }
         if( value[ 0 ] == 'f' ) {
            return false;
         }
      }
      throw internal::conversion_failure( internal::value_message( "bool", "expected 't' or 'f'", value ) );
   }

   auto result_traits< char >::parse( const char* value ) -> char
   {
      if( ( value[ 0 ] == '\0' ) || ( static_cast< unsigned char >( value[ 0 ] ) >= 0x80 ) || ( value[ 1 ] != '\0' ) ) {
         throw internal::conversion_failure( internal::value_message( "char", "expected one ASCII character", value ) );
      }
      return value[ 0 ];
   }

}  // namespace tao::pq
