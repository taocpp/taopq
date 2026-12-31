// Copyright (c) 2023-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits.hpp>

// Verify the native specialization before including the other result headers.
static_assert( tao::pq::result_type_direct< tao::pq::oid > );
static_assert( tao::pq::result_traits< tao::pq::oid >::self_contained );
static_assert( tao::pq::result_traits< tao::pq::oid >::from( "0" ) == tao::pq::oid::invalid );
static_assert( tao::pq::result_traits< tao::pq::oid >::from( "00023" ) == tao::pq::oid::int4 );
static_assert( tao::pq::result_traits< tao::pq::oid >::from( "4294967295" ) == static_cast< tao::pq::oid >( 4294967295U ) );

#include "utils/macros.hpp"
#include "utils/result_traits.hpp"

#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <vector>

#include <tao/pq/chrono.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/result_traits_array.hpp>
#include <tao/pq/result_traits_tuple.hpp>

namespace
{
   using namespace tao::pq::test;
   using enum conversion;
   using enum lifetime;
   using tao::pq::oid;
   using tao::pq::result_traits;
   using tao::pq::result_type;

   static_assert( !result_type< wchar_t > );
   static_assert( !result_type< char8_t > );
   static_assert( !result_type< char16_t > );
   static_assert( !result_type< char32_t > );
   static_assert( !result_type< char* > );

   template< typename T >
   void check_value( const char* input, const T& expected )
   {
      using optional = result_traits< std::optional< T > >;
      TEST_ASSERT( result_traits< T >::from( input ) == expected );
      TEST_ASSERT( optional::from( input ) == expected );
      TEST_ASSERT( !optional::null() );
   }

   void check_bool()
   {
      static_assert( check_with_optional< bool, direct, self_contained >() );
      check_value< bool >( "t", true );
      check_value< bool >( "f", false );
      for( const auto* input : { "", "true", "yes", "1" } ) {
         check_invalid_conversion< bool >( input );
      }
   }

   void check_char()
   {
      static_assert( check_result< char, direct, self_contained >() );
      TEST_ASSERT( result_traits< char >::from( "\x01" ) == '\x01' );
      TEST_ASSERT( result_traits< char >::from( "\x7f" ) == '\x7f' );
      for( const auto* input : { "", "ab", "\x80", "\xff" } ) {
         check_invalid_conversion< char >( input );
      }
   }

   template< typename T >
   void check_integer()
   {
      static_assert( check_result< T, direct, self_contained >() );
      static_assert( result_traits< T >::from( "42" ) == 42 );
      using limits = std::numeric_limits< T >;
      const auto low = std::to_string( limits::min() );
      const auto high = std::to_string( limits::max() );
      TEST_ASSERT( result_traits< T >::from( low.c_str() ) == limits::min() );
      TEST_ASSERT( result_traits< T >::from( high.c_str() ) == limits::max() );
      check_invalid_conversion< T >( ( high + '0' ).c_str() );
      if constexpr( limits::is_signed ) {
         check_invalid_conversion< T >( ( low + '0' ).c_str() );
      }
      else {
         check_invalid_conversion< T >( "-1" );
      }
   }

   void check_text()
   {
      static_assert( check_with_optional< const char*, direct, borrowed >() );
      static_assert( check_with_optional< std::string_view, direct, borrowed >() );
      static_assert( check_with_optional< std::string, direct, self_contained >() );
      for( const auto* text : { "", "NULL", "Hello" } ) {
         check_value< const char* >( text, text );
         check_value< std::string_view >( text, text );
         check_value< std::string >( text, text );
      }

      std::string input = "Hello";
      const char* text = input.c_str();
      const auto owned = result_traits< std::string >::from( text );
      const auto view = result_traits< std::string_view >::from( text );
      const auto wrapped = result_traits< std::optional< std::string_view > >::from( text );
      TEST_ASSERT( view.data() == text );
      TEST_ASSERT( wrapped && ( wrapped->data() == text ) );
      input.front() = 'J';
      TEST_ASSERT( owned == "Hello" );
      TEST_ASSERT( ( view == "Jello" ) && ( *wrapped == view ) );
   }

   void check_oid()
   {
      static_assert( check_with_optional< oid, direct, self_contained >() );
      check_value< oid >( "0", oid::invalid );
      check_value< oid >( "00023", oid::int4 );
      check_value< oid >( "4294967295", static_cast< oid >( 4294967295U ) );
      for( const auto* input : { "", "-1", "+23", " 23", "23 ", "23x", "pg_class", "4294967296" } ) {
         check_invalid_conversion< oid >( input );
         check_invalid_conversion< std::optional< oid > >( input );
      }
   }

   template< typename T >
   auto failure( const char* input, const std::vector< std::size_t >& indices = {} ) -> std::string
   {
      try {
         (void)result_traits< T >::from( input );
         TEST_FAILED;
      }
      catch( const tao::pq::conversion_error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( tao::pq::conversion_error ) );
         TEST_ASSERT( !e.diagnostics.row && !e.diagnostics.column && !e.diagnostics.column_name );
         TEST_ASSERT( e.diagnostics.array_indices == indices );
         return e.what();
      }
   }

   template< typename T >
   void check_floating_point_diagnostics( const std::string_view type )
   {
      const auto check = [ type ]( const char* input, const std::string_view reason ) {
         const auto message = failure< T >( input );
         TEST_ASSERT( message.contains( type ) && message.contains( input ) && message.ends_with( reason ) );
      };
      for( const auto* input : { "", " ", "+", "-", " 1" } ) {
         check( input, "invalid number" );
      }
      check( "1 ", "trailing characters" );
      check( "1e-45x", "trailing characters" );
      check( "0x", "unexpected hexadecimal prefix" );
      for( const auto* input : { "1e10000", "-1e10000", "1e-10000", "-1e-10000" } ) {
         check( input, "number out of range" );
      }
   }

   void check_diagnostics()
   {
      check_floating_point_diagnostics< float >( "float" );
      check_floating_point_diagnostics< double >( "double" );
      check_floating_point_diagnostics< long double >( "long double" );

      TEST_ASSERT( failure< int >( "" ) == "cannot convert '' to int: invalid number" );
      TEST_ASSERT( failure< int >( "12x" ) == "cannot convert '12x' to int: trailing characters" );
      TEST_ASSERT( failure< int >( "999999999999999999999" ).ends_with( "number out of range" ) );
      TEST_ASSERT( failure< oid >( "-1" ).contains( "tao::pq::oid" ) );
      TEST_ASSERT( failure< bool >( "yes" ).ends_with( "bool: expected 't' or 'f'" ) );
      TEST_ASSERT( failure< char >( "ab" ).ends_with( "char: expected one ASCII character" ) );
      TEST_ASSERT( failure< tao::pq::binary >( "text" ).contains( "BYTEA prefix" ) );
      TEST_ASSERT( failure< tao::pq::binary >( "\\xf" ).contains( "odd number" ) );
      TEST_ASSERT( failure< tao::pq::binary >( "\\xgg" ).contains( "invalid hexadecimal BYTEA digit" ) );
      TEST_ASSERT( failure< std::chrono::year_month_day >( "bad" ).contains( "year_month_day" ) );
      TEST_ASSERT( failure< std::chrono::year_month_day >( "01/02/2000" ).ends_with( "expected ISO date" ) );
      TEST_ASSERT( failure< std::chrono::year_month_day >( "1900-02-29" ).ends_with( "invalid or out-of-range date" ) );
      TEST_ASSERT( failure< std::chrono::hh_mm_ss< std::chrono::seconds > >( "12-34-56" ).ends_with( "expected ':'" ) );
      TEST_ASSERT( failure< std::chrono::hh_mm_ss< std::chrono::seconds > >( "24:00:01" ).ends_with( "invalid time of day" ) );
      TEST_ASSERT( failure< std::chrono::sys_seconds >( "1970-01-01 00:00:00+15:60" ).ends_with( "invalid UTC offset" ) );
      TEST_ASSERT( failure< std::chrono::local_seconds >( "1970-01-01 00:00:00+00" ).ends_with( "unexpected trailing characters" ) );
      TEST_ASSERT( failure< std::chrono::sys_seconds >( "32767-12-31 23:00:00-01" ).ends_with( "timestamp outside supported calendar range" ) );
      TEST_ASSERT( failure< std::chrono::hours >( "1 day" ).ends_with( "expected time-only interval" ) );
      TEST_ASSERT( failure< std::chrono::days >( "1 day 01:00:00" ).ends_with( "expected day-only interval" ) );
      TEST_ASSERT( failure< std::chrono::months >( "1 mon 1 day" ).ends_with( "expected year and month interval" ) );
      TEST_ASSERT( failure< std::chrono::microseconds >( "2562047788:00:54.775808" ).ends_with( "interval outside microsecond range" ) );
      TEST_ASSERT( failure< std::chrono::seconds >( "00:00:00.1" ).ends_with( "inexact chrono conversion" ) );

      // Input positions are independent of PostgreSQL lower bounds and duplicate removal.
      TEST_ASSERT( failure< std::set< int > >( "[5:7]={1,1,NULL}", { 2 } ).ends_with( "unexpected NULL value" ) );
      TEST_ASSERT( failure< std::vector< std::tuple< int > > >( "{1,x}", { 1 } ).ends_with( "invalid number" ) );
      TEST_ASSERT( failure< std::vector< std::vector< unsigned > > >( "{{1,2},{-1,4}}", { 1, 0 } ).ends_with( "unexpected minus sign" ) );
      TEST_ASSERT( failure< std::vector< int > >( "{1,}", { 1 } ).ends_with( "missing array element" ) );

      TEST_ASSERT( failure< std::vector< std::chrono::seconds > >( "{00:00:00,00:00:00.1}", { 1 } ).ends_with( "inexact chrono conversion" ) );
      TEST_ASSERT( failure< std::vector< int > >( "[oops]={1}" ).contains( "array lower bound" ) );

      TEST_ASSERT( failure< int >( "a\n'b\\c" ) == "cannot convert 'a\\x0a\\'b\\\\c' to int: invalid number" );
      const std::string prefix( 63, 'x' );
      TEST_ASSERT( failure< int >( ( prefix + 'y' ).c_str() ) == ( "cannot convert '" + prefix + "y' to int: invalid number" ) );
      const auto long_input = prefix + "\xc3\xa4" + std::string( 8192, 'y' );
      TEST_ASSERT( failure< int >( long_input.c_str() ) == ( "cannot convert '" + prefix + "'... to int: invalid number" ) );
   }
}  // namespace

auto main() -> int
{
   check_bool();
   check_char();
   check_integer< signed char >();
   check_integer< unsigned char >();
   check_integer< short >();
   check_integer< unsigned short >();
   check_integer< int >();
   check_integer< unsigned >();
   check_integer< long >();
   check_integer< unsigned long >();
   check_integer< long long >();
   check_integer< unsigned long long >();
   for( const auto* input : { "", "+42", " 42", "42 ", "42x" } ) {
      check_invalid_conversion< int >( input );
   }
   check_invalid_conversion< unsigned long long >( "18446744073709551616" );
   check_text();
   check_oid();
   check_diagnostics();
}
