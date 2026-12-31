// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/copy_parser.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <array>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <tao/pq/exception.hpp>

namespace
{
   using tao::pq::internal::parse_copy_row;
   using namespace std::string_view_literals;

   void check_copy_count()
   {
      using tao::pq::internal::parse_copy_count;
      TEST_ASSERT( parse_copy_count( "COPY 0" ) == 0 );
      TEST_ASSERT( parse_copy_count( "COPY 123" ) == 123 );
      constexpr auto max = std::numeric_limits< std::size_t >::max();
      const auto largest = "COPY " + std::to_string( max );
      TEST_ASSERT( parse_copy_count( largest ) == max );

      const auto reject_tag = []( const std::string_view tag ) {
         try {
            std::ignore = parse_copy_count( tag );
            TEST_FAILED;
         }
         catch( const tao::pq::result_error& e ) {
            TEST_ASSERT( std::string_view( e.what() ) == "unexpected COPY command tag" );
         }
      };
      for( const auto* tag : { "", "DELETE 0", "COPY", "COPY ", "COPY  1", "COPY -1", "COPY +1", "COPY 1 ", "COPY 1x" } ) {
         reject_tag( tag );
      }
      reject_tag( largest + "0" );
   }

   void check( const std::string_view input, const std::initializer_list< const char* > expected )
   {
      std::vector< char > buffer( input.begin(), input.end() );
      std::vector< const char* > fields( expected.size(), "unset" );
      parse_copy_row( buffer, fields );
      std::size_t column = 0;
      for( const auto* value : expected ) {
         const auto* field = fields[ column++ ];
         if( value ) {
            TEST_ASSERT( ( field >= buffer.data() ) && ( field < ( buffer.data() + buffer.size() ) ) );
            TEST_ASSERT( std::string_view( field ) == value );
         }
         else {
            TEST_ASSERT( field == nullptr );
         }
      }
   }

   void reject( const std::string_view input, const std::size_t columns, const std::string_view message = {} )
   {
      std::vector< char > buffer( input.begin(), input.end() );
      std::vector< const char* > fields( columns );
      try {
         parse_copy_row( buffer, fields );
         TEST_FAILED;
      }
      catch( const tao::pq::result_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ).contains( message ) );
         TEST_ASSERT( !std::string_view( e.what() ).contains( "secret" ) );
      }
   }

   void check_bounds()
   {
      std::array buffer{ '#', '\\', 'n', '\t', 'a', '\n', '#' };
      const char marker = '#';
      std::array< const char*, 4 > fields{ &marker, nullptr, nullptr, &marker };
      const auto input = std::span( buffer ).subspan( 1, 5 );
      const auto output = std::span( fields ).subspan( 1, 2 );
      parse_copy_row( input, output );
      TEST_ASSERT( fields[ 1 ] == &buffer[ 1 ] );
      TEST_ASSERT( std::string_view( fields[ 1 ] ) == "\n" );
      TEST_ASSERT( std::string_view( fields[ 2 ] ) == "a" );
      TEST_ASSERT( ( buffer.front() == '#' ) && ( buffer.back() == '#' ) );
      TEST_ASSERT( ( fields.front() == &marker ) && ( fields.back() == &marker ) );

      buffer = { '#', 'a', '\t', 'b', '\t', '\n', '#' };
      try {
         parse_copy_row( input, output );
         TEST_FAILED;
      }
      catch( const tao::pq::result_error& ) {
         TEST_ASSERT( ( buffer.front() == '#' ) && ( buffer.back() == '#' ) );
         TEST_ASSERT( ( fields.front() == &marker ) && ( fields.back() == &marker ) );
      }
   }

   void run()
   {
      check_copy_count();
      check( "\n", {} );
      check( "\n", { "" } );
      check( "abc\n", { "abc" } );
      check( "\t\tfoo\t\t\n", { "", "", "foo", "", "" } );
      check( "\\N\t\\N\t\t\\\\N\t\\N\n", { nullptr, nullptr, "", "\\N", nullptr } );
      check( "\\b\\f\\n\\r\\t\\v\\\\\n", { "\b\f\n\r\t\v\\" } );
      check( "a\\tb\\nc\t\xc3\xa4\xe2\x82\xac\n", { "a\tb\nc", "\xc3\xa4\xe2\x82\xac" } );

      reject( "", 0 );
      reject( "a\n", 0 );
      reject( "\n\n", 0 );
      reject( "a\nb\n", 1, "unexpected newline" );
      reject( "a\nb", 1, "final newline" );
      reject( "a\tb\n", 3, "2 columns, expected 3" );
      reject( "a\tb\t\n", 2, "more than 2 columns" );
      reject( "a\0b\n"sv, 1, "byte 1" );
      reject( "a\r\n", 1, "byte 1" );
      reject( "a\\\n", 1, "incomplete COPY escape" );
      reject( "a\\\tb\n", 2, "incomplete COPY escape" );
      reject( "secret\t\\q\n", 2, "byte 7" );
      reject( "abc\\N\n", 1, "NULL marker" );
      reject( "\\Nabc\n", 1, "NULL marker" );
      reject( "\\N\\N\n", 1, "NULL marker" );

      constexpr auto row = "abc\t\\N\t\\txyz\n"sv;
      for( std::size_t size = 0; size < row.size(); ++size ) {
         reject( row.substr( 0, size ), 3, "final newline" );
      }
      check_bounds();
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
