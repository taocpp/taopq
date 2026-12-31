// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/parameter_traits.hpp"
#include "utils/result_traits.hpp"

#include <array>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <list>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

template<>
struct tao::pq::parameter_traits< tao::pq::binary_view > final
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const tao::pq::binary_view bytes )
      : tao::pq::parameter_traits< int >( static_cast< int >( bytes.size() ) )
   {}
};

namespace
{
   using namespace tao::pq::test;

   static_assert( check_result< tao::pq::binary, conversion::direct, lifetime::self_contained >() );
   static_assert( check_vector< tao::pq::binary >() );
   static_assert( !tao::pq::is_array_result< std::vector< std::byte > > );
   static_assert( !tao::pq::result_type< std::span< std::byte > > );
   static_assert( !tao::pq::result_type< std::span< std::byte, 42 > > );
   static_assert( !tao::pq::result_type< std::span< const std::byte, 42 > > );

   template< typename... Ts >
   concept can_view = requires( Ts&&... args ) { tao::pq::to_binary_view( std::forward< Ts >( args )... ); };

   template< typename... Ts >
   concept can_copy = requires( Ts&&... args ) { tao::pq::to_binary( std::forward< Ts >( args )... ); };

   template< typename... Ts >
   concept rejected = !can_view< Ts... > && !can_copy< Ts... >;

   using buffer = std::array< unsigned char, 4 >;

   struct data_and_size
   {
      [[nodiscard]] auto data() const -> const char*;
      [[nodiscard]] auto size() const -> std::size_t;
   };

   static_assert( can_view< buffer& > && can_view< const buffer& > );
   static_assert( can_view< std::string& > && can_view< const std::string& > );
   static_assert( can_view< tao::pq::binary& > && can_view< const tao::pq::binary& > );
   static_assert( can_view< std::string_view > && can_view< tao::pq::binary_view > );
   static_assert( can_view< std::span< char, 4 > > && can_view< const char ( & )[ 4 ] > );
   static_assert( !can_view< buffer > && can_copy< buffer > );
   static_assert( !can_view< std::string > && can_copy< std::string > );
   static_assert( !can_view< const std::string > && can_copy< const std::string > );
   static_assert( !can_view< tao::pq::binary > && can_copy< tao::pq::binary > );
   static_assert( rejected< std::list< char >& > );
   static_assert( rejected< data_and_size& > );
   static_assert( rejected< std::ranges::subrange< char*, std::unreachable_sentinel_t >& > );
   static_assert( rejected< std::vector< int >& > );
   static_assert( rejected< std::span< volatile char > > );
   static_assert( rejected< char* > && rejected< std::nullptr_t > );
   static_assert( rejected< int*, std::size_t > );
   static_assert( rejected< void*, std::size_t > );
   static_assert( rejected< volatile char*, std::size_t > );

   struct access_failure
   {};

   struct throwing_buffer
   {
      bool fail_data;

      [[nodiscard]] auto begin() const -> const char*
      {
         return nullptr;
      }
      [[nodiscard]] auto end() const -> const char*
      {
         return nullptr;
      }

      [[nodiscard]] auto data() const -> const char*
      {
         if( fail_data ) {
            throw access_failure{};
         }
         return nullptr;
      }

      [[nodiscard]] auto size() const -> std::size_t
      {
         if( !fail_data ) {
            throw access_failure{};
         }
         return 0;
      }
   };

   template< typename Exception >
   void expect_exception( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const Exception& ) {
      }
   }

   void check_view_customization()
   {
      tao::pq::binary bytes{ std::byte{ 0xab } };
      check_plain_text( tao::pq::binary_view( bytes ), "1" );
      constexpr column expected{ tao::pq::oid::bytea, 0, 0, R"(\xab)", R"(\\xab)" };
      check_encoding( bytes, std::array{ expected }, expected.copy );
      check_encoding( std::span( bytes ), std::array{ expected }, expected.copy );
   }

   void check_null( const auto pointer )
   {
      TEST_ASSERT( tao::pq::to_binary_view( pointer, 0 ).empty() );
      TEST_ASSERT( tao::pq::to_binary( pointer, 0 ).empty() );
      expect_exception< std::invalid_argument >( [ & ] { (void)tao::pq::to_binary_view( pointer, 1 ); } );
      expect_exception< std::invalid_argument >( [ & ] { (void)tao::pq::to_binary( pointer, 1 ); } );
   }

}  // namespace

int main()
{
   check_view_customization();
   check_null( nullptr );
   check_null( static_cast< const char* >( nullptr ) );
   check_null( static_cast< std::byte* >( nullptr ) );
   for( const throwing_buffer input : { throwing_buffer{ true }, throwing_buffer{ false } } ) {
      expect_exception< access_failure >( [ & ] { (void)tao::pq::to_binary_view( input ); } );
      expect_exception< access_failure >( [ & ] { (void)tao::pq::to_binary( input ); } );
   }

   const tao::pq::binary empty;
   TEST_ASSERT( tao::pq::to_binary_view( empty ).empty() );
   TEST_ASSERT( tao::pq::to_binary( empty ).empty() );
   TEST_ASSERT( tao::pq::to_binary_view( std::span< char >{} ).empty() );
   TEST_ASSERT( tao::pq::to_binary( std::string_view{} ).empty() );

   char padded[ 5 ] = "A\0B";
   TEST_ASSERT( tao::pq::to_binary_view( padded ).size() == sizeof( padded ) );
   TEST_ASSERT( tao::pq::to_binary( padded ) == tao::pq::binary{ std::byte{ 'A' }, std::byte{}, std::byte{ 'B' }, std::byte{}, std::byte{} } );
   const auto substring = tao::pq::to_binary_view( std::string_view( padded, 3 ).substr( 1 ) );
   const auto slice = tao::pq::to_binary_view( std::span( padded ).subspan( 1, 2 ) );
   TEST_ASSERT( ( substring.data() == slice.data() ) && ( substring.size() == 2 ) );
   TEST_ASSERT( tao::pq::to_binary( std::string( padded, 3 ) ) == tao::pq::to_binary( padded, 3 ) );

   std::array< unsigned char, 3 > data{ 0x41, 0x00, 0xff };
   const auto view = tao::pq::to_binary_view( data );
   const auto copy = tao::pq::to_binary( data );
   TEST_ASSERT( view.size() == data.size() );
   TEST_ASSERT( copy == tao::pq::binary{ std::byte{ 0x41 }, std::byte{ 0 }, std::byte{ 0xff } } );
   data[ 1 ] = 0x42;
   TEST_ASSERT( view[ 1 ] == std::byte{ 0x42 } );
   TEST_ASSERT( copy[ 1 ] == std::byte{ 0 } );

   TEST_ASSERT( tao::pq::to_binary_view( data.data() + 1, 2 ).data() == ( view.data() + 1 ) );
   TEST_ASSERT( tao::pq::to_binary( data.data() + 1, 2 ) == tao::pq::binary{ std::byte{ 0x42 }, std::byte{ 0xff } } );
   TEST_ASSERT( tao::pq::to_binary_view( data.data(), 0 ).empty() );
   TEST_ASSERT( tao::pq::to_binary( data.data(), 0 ).empty() );
   TEST_ASSERT( tao::pq::to_binary( "A" ) == tao::pq::binary{ std::byte{ 0x41 }, std::byte{ 0 } } );

   using traits = tao::pq::result_traits< tao::pq::binary >;

   TEST_ASSERT( traits::from( "\\x" ).empty() );

   constexpr char digits[] = "0123456789abcdef";
   std::string hex = "\\x";
   tao::pq::binary expected;
   for( unsigned i = 0; i < 256; ++i ) {
      hex += digits[ i >> 4 ];
      hex += digits[ i & 15 ];
      expected.push_back( static_cast< std::byte >( i ) );
   }
   TEST_ASSERT( traits::from( hex.c_str() ) == expected );

   for( const auto* input : { "", "00", "0x00", "\\y00", "\\x0", "\\x00g0", "\\x000g", "\\xAF", "\\x0:", "\\x\x80\xff", "\\x0\xff" } ) {
      check_invalid_conversion< tao::pq::binary >( input );
   }
}
