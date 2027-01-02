// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/parameter_traits.hpp"
#include "utils/macros.hpp"

#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <limits>
#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq/binary.hpp>
#include <tao/pq/bind.hpp>
#include <tao/pq/chrono.hpp>
#include <tao/pq/internal/config.hpp>
#include <tao/pq/internal/direct_parameter_traits.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/parameter_traits_array.hpp>
#include <tao/pq/parameter_traits_optional.hpp>
#include <tao/pq/result_traits.hpp>

namespace
{
   struct custom_array : std::vector< int >
   {};
}  // namespace

template<>
inline constexpr bool tao::pq::is_array_parameter< custom_array > = true;

template<>
struct tao::pq::bind< std::array< std::byte, 1 > >
{
   [[nodiscard]] static auto to_taopq( const std::array< std::byte, 1 >& bytes ) -> int
   {
      return std::to_integer< int >( bytes.front() );
   }
};

template<>
struct tao::pq::parameter_traits< std::span< const std::byte, 1 > > final
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const std::span< const std::byte, 1 > bytes )
      : tao::pq::parameter_traits< int >( std::to_integer< int >( bytes.front() ) )
   {}
};

template<>
struct tao::pq::parameter_traits< custom_array > final
   : tao::pq::parameter_traits< std::vector< int > >
{
   using parameter_traits< std::vector< int > >::parameter_traits;
};

namespace
{
   using namespace tao::pq::test;
   using tao::pq::oid;
   using tao::pq::parameter_traits;

   template< typename T, oid Type, bool is_self_contained >
   consteval auto check_leaf() -> bool
   {
      static_assert( check_scalar_arguments< T >() );
      return check_text_traits< T, Type, is_self_contained >();
   }

   static_assert( check_leaf< std::string, oid::invalid, false >() );
   static_assert( check_leaf< std::string_view, oid::invalid, true >() );
   static_assert( check_leaf< oid, oid::oid, true >() );

   // A memberwise copy includes every byte after the terminator.
   consteval auto check_buffer_copy() -> bool
   {
      tao::pq::internal::buffer_helper< 4 > buffer;
      const auto copy = buffer;
      return copy.value< 0 >()[ 3 ] == '\0';
   }

   static_assert( check_buffer_copy() );

   using tao::pq::internal::direct_parameter_traits;

   static_assert( tao::pq::is_array_parameter< custom_array > );
   static_assert( std::same_as< direct_parameter_traits< custom_array >, parameter_traits< custom_array > > );
   static_assert( std::same_as< direct_parameter_traits< tao::pq::null_t >, parameter_traits< tao::pq::null_t > > );
   static_assert( std::same_as< direct_parameter_traits< tao::pq::binary_parameter >, parameter_traits< tao::pq::binary_parameter > > );

   template< typename T >
   void check_direct_text( const T& value )
   {
      using direct = direct_parameter_traits< const T& >;
      using traits = parameter_traits< T >;
      static_assert( direct::template type< 0 >() == traits::template type< 0 >() );
      static_assert( direct::template format< 0 >() == ( TAOPQ_USE_EXPLICIT_TEXT_LENGTHS ? 0x10000 : 0 ) );
      const traits ordinary( value );
      const direct bound( value );
      const std::string_view expected( ordinary.template value< 0 >() );
      TEST_ASSERT( expected == bound.template value< 0 >() );
      TEST_ASSERT( bound.template length< 0 >() == ( TAOPQ_USE_EXPLICIT_TEXT_LENGTHS ? static_cast< int >( expected.size() ) : 0 ) );
   }

   void check_direct_parameters()
   {
      check_direct_text( true );
      check_direct_text( false );
      check_direct_text( 'q' );
      TEST_THROWS( direct_parameter_traits< char >( '\0' ) );
      TEST_THROWS( direct_parameter_traits< char >( '\x80' ) );
      check_direct_text( oid::int4 );
      check_direct_text( std::chrono::year{ 2026 } / 1 / 2 );
      std::byte bytes[]{ std::byte{ 0 }, std::byte{ 255 } };
      check_direct_text( std::to_array( bytes ) );
      check_direct_text( std::span( bytes ) );
      check_direct_text( std::span( std::as_const( bytes ) ) );
      check_direct_text( tao::pq::binary_view{} );
      check_direct_text( std::pmr::vector< std::byte >{ bytes[ 0 ], bytes[ 1 ] } );
      check_direct_text( std::vector< int >{} );
      const std::vector< std::string > strings{
         "", "a,b", R"(c"d)"
      };
      check_direct_text( strings );
      const auto stored = tao::pq::as_array( strings );
      check_direct_text( stored );
      const direct_parameter_traits< decltype( stored ) > bound( stored );
      const parameter_traits< std::decay_t< decltype( stored ) > > ordinary( stored );
      TEST_ASSERT( bound.value< 0 >() == ordinary.value< 0 >() );
   }

   void check_null()
   {
      using tao::pq::null_t;
      static_assert( check_leaf< null_t, oid::invalid, true >() );
      static_assert( std::is_nothrow_constructible_v< parameter_traits< null_t >, null_t > );
      check_encoding( tao::pq::null, untyped_null, "NULL" );
   }

   void check_bool()
   {
      static_assert( check_leaf< bool, oid::invalid, true >() );
      static_assert( std::is_nothrow_constructible_v< parameter_traits< bool >, bool > );
      check_plain_text( false, "FALSE" );
      check_plain_text( true, "TRUE" );
   }

   void check_char()
   {
      static_assert( check_leaf< char, oid::invalid, true >() );
      constexpr parameter_traits< char > letter( 'A' );
      static_assert( std::string_view( letter.value< 0 >() ) == "A" );

      check_encoding( '\x01', std::array{ column{ oid::invalid, 0, 0, "\x01", "\x01" } }, "\"\x01\"" );
      check_encoding( '\x7f', std::array{ column{ oid::invalid, 0, 0, "\x7f", "\x7f" } }, "\"\x7f\"" );
      check_encoding( '"', std::array{ column{ oid::invalid, 0, 0, "\"", "\"" } }, R"("\"")" );
      check_encoding( '\\', std::array{ column{ oid::invalid, 0, 0, "\\", "\\\\" } }, R"("\\")" );
      check_encoding( '\t', std::array{ column{ oid::invalid, 0, 0, "\t", "\\\t" } }, "\"\t\"" );
      check_invalid_text( '\0' );
      check_invalid_text( '\x80' );
      check_invalid_text( '\xff' );
   }

   static_assert( !std::is_constructible_v< parameter_traits< int >, double > );
   static_assert( !std::is_constructible_v< parameter_traits< int >, std::string > );
   static_assert( !std::is_constructible_v< parameter_traits< unsigned >, int > );

   template< typename T >
   void check_integer()
   {
      using traits = parameter_traits< T >;
      using result = tao::pq::result_traits< T >;
      using limits = std::numeric_limits< T >;
      static_assert( check_leaf< T, oid::invalid, true >() );
      static_assert( std::is_nothrow_constructible_v< traits, T > );

      check_direct_text( limits::min() );
      check_direct_text( limits::max() );
      constexpr traits low( limits::min() );
      constexpr traits high( limits::max() );
      static_assert( result::from( low.template value< 0 >() ) == limits::min() );
      static_assert( result::from( high.template value< 0 >() ) == limits::max() );

      if constexpr( std::is_signed_v< T > ) {
         constexpr traits number( T{ -42 } );
         static_assert( std::string_view( number.template value< 0 >() ) == "-42" );
         check_plain_text( limits::min(), std::to_string( limits::min() ) );
         check_plain_text( T{ -42 }, "-42" );
      }
      check_plain_text( T{ 0 }, "0" );
      check_plain_text( T{ 42 }, "42" );
      check_plain_text( limits::max(), std::to_string( limits::max() ) );
   }

   template< typename T >
   void check_floating_point()
   {
      using limits = std::numeric_limits< T >;
      static_assert( check_leaf< T, oid::invalid, true >() );
      for( const T value : { T{ 0 }, -T{ 0 }, T{ 1.5 }, limits::max(), limits::infinity(), -limits::infinity(), limits::quiet_NaN() } ) {
         check_direct_text( value );
      }
      check_plain_text( T{ 0 }, "0" );
      check_plain_text( -T{ 0 }, "-0" );
      check_plain_text( T{ 1.5 }, "1.5" );
      check_plain_text( T{ -1.25 }, "-1.25" );
      check_plain_text( limits::infinity(), "INF" );
      check_plain_text( -limits::infinity(), "-INF" );
      check_plain_text( limits::quiet_NaN(), "NAN" );
   }

   template< typename T >
   void check_text_escaping()
   {
      char escaped[] = "a\"\\";
      char controls[] = "\b\f\n\r\t\vtext";
      check_encoding( T{ escaped }, std::array{ column{ oid::invalid, 0, 0, "a\"\\", R"(a"\\)" } }, R"("a\"\\")" );
      check_encoding( T{ controls }, std::array{ column{ oid::invalid, 0, 0, controls, "\\\b\\\f\\\n\\\r\\\t\\\vtext" } }, "\"\b\f\n\r\t\vtext\"" );
   }

   static_assert( check_argument< std::nullptr_t, calls{} >() );
   static_assert( check_argument< volatile char*, calls{} >() );

   template< typename P >
   void check_pointer()
   {
      using traits = parameter_traits< P >;
      static_assert( check_leaf< P, oid::invalid, false >() );
      static_assert( check_argument< volatile P&, calls{} >() );
      // Exercising the length error through a C string would require over INT_MAX bytes.
      static_assert( !std::is_nothrow_constructible_v< traits, P > );
      static_assert( !std::is_nothrow_constructible_v< traits, P& > );
      static_assert( !std::is_constructible_v< traits, std::string > );
      static_assert( !std::is_constructible_v< traits, std::string_view > );

      P missing = nullptr;
      check_encoding( missing, untyped_null, "NULL" );
      char empty[] = "";
      check_encoding( P{ empty }, empty_text, R"("")" );
      char text[] = "NULL\0ignored";
      P pointer = text;
      TEST_ASSERT( traits( pointer ).template value< 0 >() == text );
      check_encoding( pointer, literal_null, R"("NULL")" );
      check_text_escaping< P >();
   }

   void check_buffers()
   {
      using buffer = char[ 8 ];
      static_assert( check_argument< buffer&, all_calls >() );
      static_assert( check_argument< const buffer&, all_calls >() );
      static_assert( check_argument< buffer&&, all_calls >() );
      static_assert( check_argument< const buffer&&, all_calls >() );
      static_assert( check_argument< volatile buffer&, calls{} >() );
      static_assert( check_argument< char ( & )[], calls{} >() );
      static_assert( check_argument< const char ( & )[], calls{} >() );
      static_assert( !std::is_constructible_v< parameter_traits< char* >, char ( & )[] > );
      static_assert( !std::is_constructible_v< parameter_traits< const char* >, const char ( & )[] > );

      char empty[ 1 ] = {};
      check_encoding( empty, empty_text, R"("")" );
      check_encoding( "", empty_text, R"("")" );
      const char literal[] = "NULL";
      TEST_ASSERT( parameter_traits< const char* >( literal ).value< 0 >() == literal );
      check_encoding( literal, literal_null, R"("NULL")" );

      // Only a mutable buffer may have unused capacity after the first terminator.
      buffer padded = "NULL";
      TEST_ASSERT( parameter_traits< char* >( padded ).value< 0 >() == padded );
      check_encoding( padded, literal_null, R"("NULL")" );
      check_invalid_text( std::as_const( padded ) );
      padded[ 5 ] = 'x';
      check_encoding( std::move( padded ), literal_null, R"("NULL")" );
      check_invalid_text( "abc\0def" );
      const char incomplete[] = { 'a', 'b' };
      char unterminated[] = { 'x' };
      check_invalid_text( incomplete );
      check_invalid_text( unterminated );
   }

   static_assert( !std::is_constructible_v< parameter_traits< std::string >, std::string_view > );
   static_assert( !std::is_constructible_v< parameter_traits< std::string_view >, std::string > );

   void check_text_parameters()
   {
      using tao::pq::internal::check_text_parameter;

      const auto check = []( auto& input, const char* data, const int size ) {
         const auto value = check_text_parameter( input );
         TEST_ASSERT( ( value.data == data ) && ( value.size == size ) );
      };
      const std::string text = "1234suffix";
      const std::string_view prefix( text.data(), 4 );
      check( text, text.data(), 10 );
      check( prefix, text.data(), 4 );

      const char literal[] = "1234";
      char buffer[] = "12\0suffix";
      const char* pointer = buffer;
      check( literal, literal, 4 );
      check( buffer, buffer, 2 );
      check( pointer, buffer, 2 );
      pointer = nullptr;
      check( pointer, nullptr, 0 );

      const std::string_view empty;
      const auto value = check_text_parameter( empty );
      TEST_ASSERT( ( value.data != nullptr ) && ( value.size == 0 ) );
   }

   template< typename T >
   void check_text()
   {
      struct implicit_text
      {
         operator T() const;
      };

      using traits = parameter_traits< T >;
      static_assert( check_argument< volatile T&, calls{} >() );
      static_assert( !std::is_constructible_v< traits, implicit_text > );
      static_assert( !std::is_constructible_v< traits, char* > );
      static_assert( !std::is_constructible_v< traits, const char* > );
      static_assert( !std::is_constructible_v< traits, char ( & )[ 4 ] > );
      static_assert( !std::is_constructible_v< traits, decltype( "a\0b" ) > );
      static_assert( !std::is_constructible_v< traits, const char ( & )[] > );

      check_encoding( T{}, empty_text, R"("")" );
      check_encoding( T{ "" }, empty_text, R"("")" );
      check_encoding( T{ "NULL" }, literal_null, R"("NULL")" );
      check_encoding( T{ "1234suffix", 4 }, std::array{ column{ oid::invalid, 0, 0, "1234", "1234" } }, R"("1234")" );
      check_text_escaping< T >();

      for( const auto& input : { T{ "\0a", 2 }, T{ "a\0b", 3 }, T{ "a\0", 2 } } ) {
         check_invalid_text( input );
      }
   }

   void check_storage( const std::string& expected )
   {
      using borrowed = parameter_traits< std::string >;
      using owned = parameter_traits< std::string_view >;
      const borrowed ref( expected );
      TEST_ASSERT( ref.value< 0 >() == expected.c_str() );
      borrowed ref_copy( ref );
      const borrowed ref_moved( std::move( ref_copy ) );
      TEST_ASSERT( ref_moved.value< 0 >() == expected.c_str() );

      std::optional< owned > original;
      {
         std::string source = expected;
         original.emplace( std::string_view( source ) );
         source.front() = '9';
         TEST_ASSERT( original->value< 0 >() == expected );
      }
      TEST_ASSERT( original->value< 0 >() == expected );
      std::optional< owned > copy( *original );
      original.reset();
      TEST_ASSERT( copy->value< 0 >() == expected );
      const owned moved( std::move( *copy ) );
      copy.reset();
      TEST_ASSERT( moved.value< 0 >() == expected );
   }

   void check_oid()
   {
      constexpr auto maximum = static_cast< oid >( 4294967295U );
      constexpr parameter_traits< oid > id( maximum );
      static_assert( noexcept( parameter_traits< oid >( maximum ) ) );
      static_assert( std::string_view( id.value< 0 >() ) == "4294967295" );

      check_plain_text( oid::invalid, "0", oid::oid );
      check_plain_text( oid::int4, "23", oid::oid );
      check_plain_text( maximum, "4294967295", oid::oid );
   }

   void check_binary()
   {
      using tao::pq::binary;
      using tao::pq::binary_view;

      // Oversized inputs must propagate length errors without allocating a gigabyte in this test.
      static_assert( !std::is_nothrow_constructible_v< parameter_traits< binary_view >, binary_view > );
      static_assert( !std::is_nothrow_constructible_v< parameter_traits< binary >, const binary& > );

      // Binding a vector must work even when it cannot implicitly convert to a span.
      using pmr_bytes = std::pmr::vector< std::byte >;
      struct vector_only : parameter_traits< pmr_bytes >
      {
         using parameter_traits< pmr_bytes >::parameter_traits;
         vector_only( binary_view ) = delete;
      };
      static_assert( std::is_constructible_v< vector_only, const pmr_bytes& > );

      const auto check = []< typename T >( const T& input, const column& expected ) {
         static_assert( check_leaf< T, oid::bytea, true >() );
         static_assert( !tao::pq::is_array_parameter< T > );
         static_assert( parameter_traits< std::vector< T > >::template type< 0 >() == oid::bytea_array );
         check_encoding( input, std::array{ expected }, expected.copy );
      };

      // Both array and COPY input consume one level of backslash escaping.
      constexpr column empty{ oid::bytea, 0, 0, R"(\x)", R"(\\x)" };
      check( std::array< std::byte, 0 >{}, empty );
      check( binary_view{}, empty );
      check( std::span< std::byte >{}, empty );
      check( std::span< const std::byte, 0 >{}, empty );
      check( std::span< std::byte, 0 >{}, empty );
      binary bytes;
      check( bytes, empty );
      bytes.reserve( 1 );
      check( bytes, empty );

      constexpr column payload{ oid::bytea, 0, 0, R"(\x4100abff)", R"(\\x4100abff)" };
      constexpr std::array data{ std::byte{ 0x41 }, std::byte{ 0 }, std::byte{ 0xab }, std::byte{ 0xff } };
      check( data, payload );
      bytes.assign( data.begin(), data.end() );
      check( bytes, payload );
      check( pmr_bytes( bytes.begin(), bytes.end() ), payload );
      check( binary_view( bytes ), payload );
      check( binary_view( bytes ).first( 0 ), empty );
      check( std::span( bytes ), payload );
      check( std::span< const std::byte, 4 >( bytes ), payload );
      const std::span< std::byte, 4 > fixed( bytes );
      check( fixed, payload );

      check_plain_text( std::array{ data.front() }, "65" );
      check( std::array< const std::byte, 1 >{ data.front() }, column{ oid::bytea, 0, 0, R"(\x41)", R"(\\x41)" } );
      check_plain_text( std::span< const std::byte, 1 >( fixed.first< 1 >() ), "65" );
      check( fixed.first< 1 >(), column{ oid::bytea, 0, 0, R"(\x41)", R"(\\x41)" } );

      const parameter_traits< std::span< std::byte, 4 > > owned( fixed );
      bytes.front() = std::byte{ 1 };
      check_column< 0 >( owned, payload );
      check_element( owned, payload.copy );
   }

   void check_binary_parameter()
   {
      using tao::pq::binary;
      using tao::pq::binary_parameter;
      using tao::pq::binary_view;
      using traits = parameter_traits< binary_parameter >;

      struct implicit_binary
      {
         operator binary_parameter() const;
      };

      static_assert( std::is_constructible_v< traits, const binary_parameter& > );
      static_assert( std::is_constructible_v< traits, binary_parameter > );
      static_assert( !std::is_constructible_v< traits, implicit_binary > );
      static_assert( std::is_constructible_v< binary_parameter, const binary& > );
      static_assert( std::is_constructible_v< binary_parameter, std::span< std::byte, 3 > > );
      static_assert( !std::is_convertible_v< binary_view, binary_parameter > );
      static_assert( !std::is_constructible_v< binary_parameter, binary > );
      static_assert( !std::is_constructible_v< binary_parameter, std::vector< int >& > );
      static_assert( !std::is_constructible_v< binary_parameter, volatile char ( & )[ 3 ] > );
      static_assert( check_scalar_serialization< binary_parameter, false, false >() );
      static_assert( check_single_component< std::optional, binary_parameter >() );
      static_assert( !traits::self_contained );
      static_assert( ( traits::type< 0 >() == oid::bytea ) && ( traits::format< 0 >() == 1 ) );

      const char bytes[] = { 'a', '\0', 'b' };
      const traits borrowed{ binary_parameter( bytes ) };
      TEST_ASSERT( borrowed.value< 0 >() == bytes );
      check_column< 0 >( borrowed, mixed_columns[ 0 ] );
      check_encoding( binary_parameter( binary_view{} ), std::array{ column{ oid::bytea, 1, 0, "", {} } } );
      check_encoding( std::optional< binary_parameter >{}, std::array{ column{ oid::bytea, 1, 0, {}, {} } } );
   }
}  // namespace

auto main() -> int
{
   check_direct_parameters();
   check_null();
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
   check_floating_point< float >();
   check_floating_point< double >();
   check_floating_point< long double >();
   check_pointer< char* >();
   check_pointer< const char* >();
   check_buffers();
   check_text_parameters();
   check_text< std::string >();
   check_text< std::string_view >();
   check_storage( "1234" );
   check_storage( std::string( 4096, 'a' ) );
   check_oid();
   check_binary();
   check_binary_parameter();
}
