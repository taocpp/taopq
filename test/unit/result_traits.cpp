// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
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

#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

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
      TEST_ASSERT( wrapped && wrapped->data() == text );
      input.front() = 'J';
      TEST_ASSERT( owned == "Hello" );
      TEST_ASSERT( view == "Jello" && *wrapped == view );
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
}
