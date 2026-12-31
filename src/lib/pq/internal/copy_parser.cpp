// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/copy_parser.hpp>

#include <charconv>
#include <cstddef>
#include <format>
#include <string_view>
#include <system_error>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>

namespace tao::pq::internal
{
   namespace
   {
      [[nodiscard]] auto decode_escape( const char c, const std::size_t offset ) -> char
      {
         switch( c ) {
            case 'b':
               return '\b';
            case 'f':
               return '\f';
            case 'n':
               return '\n';
            case 'r':
               return '\r';
            case 't':
               return '\t';
            case 'v':
               return '\v';
            case '\\':
               return '\\';
            case 'N':
               throw result_error( std::format( "invalid COPY NULL marker at byte {}", offset ) );
            default:
               throw result_error( std::format( "invalid COPY escape at byte {}", offset ) );
         }
      }

      [[nodiscard]] auto decode_field( const std::span< char > buffer, const std::size_t begin, const std::size_t end ) -> const char*
      {
         // Test for NULL before unescaping so a literal backslash followed by N survives.
         if( std::string_view( buffer.data() + begin, end - begin ) == "\\N" ) {
            return nullptr;
         }
         auto write = begin;
         for( auto read = begin; read < end; ++read ) {
            const auto c = buffer[ read ];
            if( ( c == '\0' ) || ( c == '\r' ) ) {
               throw result_error( std::format( "invalid COPY character at byte {}", read ) );
            }
            if( c == '\\' ) {
               if( ( read + 1 ) == end ) {
                  throw result_error( std::format( "incomplete COPY escape at byte {}", read ) );
               }
               buffer[ write++ ] = decode_escape( buffer[ read + 1 ], read );
               ++read;
            }
            else {
               buffer[ write++ ] = c;
            }
         }
         // Each escape shrinks the field, so the terminator fits at or before the delimiter.
         buffer[ write ] = '\0';
         return buffer.data() + begin;
      }

   }  // namespace

   auto parse_copy_count( const std::string_view tag ) -> std::size_t
   {
      constexpr std::string_view prefix = "COPY ";
      if( tag.starts_with( prefix ) ) {
         std::size_t count;
         const auto* const end = tag.data() + tag.size();
         const auto [ ptr, ec ] = std::from_chars( tag.data() + prefix.size(), end, count );
         if( ( ec == std::errc() ) && ( ptr == end ) ) {
            return count;
         }
      }
      throw result_error( "unexpected COPY command tag" );
   }

   void throw_copy_start_error( const PGresult* result, const bool reader )
   {
      switch( PQresultStatus( result ) ) {
         case PGRES_EMPTY_QUERY:
            throw pq::error( "unexpected empty query" );
         case PGRES_COMMAND_OK:
         case PGRES_TUPLES_OK:
            throw pq::error( reader ? "COPY reader requires COPY TO STDOUT" : "COPY writer requires COPY FROM STDIN" );
         default:
            internal::throw_sqlstate( result );
      }
   }

   auto check_copy_result( PGresult* result ) -> std::size_t
   {
      if( PQresultStatus( result ) == PGRES_FATAL_ERROR ) {
         internal::throw_sqlstate( result );
      }
      return parse_copy_count( PQcmdStatus( result ) );
   }

   void parse_copy_row( const std::span< char > buffer, const std::span< const char* > fields )
   {
      const std::string_view input( buffer.begin(), buffer.end() );
      if( !input.ends_with( '\n' ) ) {
         throw result_error( "COPY row is missing its final newline" );
      }
      if( fields.empty() ) {
         if( input.size() != 1 ) {
            throw result_error( "expected an empty zero-column COPY row" );
         }
         return;
      }

      std::size_t begin = 0;
      for( std::size_t column = 0; column < fields.size(); ++column ) {
         // The final newline guarantees a delimiter. Decoding only touches the current field.
         const auto end = input.find_first_of( "\t\n", begin );
         if( input[ end ] == '\n' ) {
            if( ( end + 1 ) != input.size() ) {
               throw result_error( std::format( "unexpected newline in COPY row at byte {}", end ) );
            }
            if( ( column + 1 ) != fields.size() ) {
               throw result_error( std::format( "COPY row contains {} columns, expected {}", column + 1, fields.size() ) );
            }
         }
         else if( ( column + 1 ) == fields.size() ) {
            throw result_error( std::format( "COPY row contains more than {} columns", fields.size() ) );
         }

         fields[ column ] = decode_field( buffer, begin, end );
         begin = end + 1;
      }
   }

}  // namespace tao::pq::internal
