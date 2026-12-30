// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/parameter_traits_aggregate.hpp>

#include <string>

namespace example
{
   struct flags
   {
      int id;
      unsigned int mode : 3;
      const std::string& name;
      mutable signed int offset : 5;
   };

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< example::flags > = true;

// The aggregate header alone must suffice for these member types.
static_assert( tao::pq::parameter_type_direct< example::flags > );

template< typename T >
concept exposes_result_type = requires { typename tao::pq::parameter_traits< T >::result_t; };

static_assert( !exposes_result_type< example::flags > );

#include "utils/macros.hpp"
#include "utils/parameter_traits.hpp"
#include "utils/parameter_types.hpp"

#include <array>
#include <concepts>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq/parameter_traits_optional.hpp>
#include <tao/pq/parameter_traits_tuple.hpp>
#include <tao/pq/result_traits_aggregate.hpp>
#include <tao/pq/result_traits_tuple.hpp>

namespace example
{
   enum class bit : unsigned
   {
      off,
      on
   };

   using fields = std::tuple< const const_input&, const int& >;

   struct sql_only
   {
      tao::pq::binary_parameter data;
   };

   struct bit_field
   {
      bit value : 1;
   };

   template< typename T, typename Id = int >
   struct entry
   {
      Id id;
      T value;
   };

   struct buffers
   {
      char first[ 4 ];
      int& id;
      const char second[ 8 ];
      std::tuple< int&, const std::string& > details;
      bit enabled : 1;
      char last[ 4 ];
   };

   struct default_reference
   {
      static inline int default_id;
      int& id = default_id;
      char label[ 128 ];
   };

   struct wide_record
   {
      int a0, a1, a2, a3, a4, a5, a6, a7, a8, a9;
      int b0, b1, b2, b3, b4, b5, b6, b7, b8, b9;
      int c0, c1, c2, c3, c4, c5, c6, c7, c8, c9;
      int d0, d1, d2, d3, d4, d5, d6, d7, d8, d9;
      int e0, e1, e2, e3, e4, e5, e6, e7, e8, e9;
      int f0, f1, f2, f3, f4, f5, f6, f7, f8, f9;
      int g0, g1, g2, g3, g4, g5, g6, g7, g8, g9;
      int h0, h1, h2, h3, h4, h5, h6, h7, h8, h9;
      int i0, i1, i2, i3, i4, i5, i6, i7, i8, i9;
      int j0, j1, j2, j3, j4, j5, j6, j7;
      char label[ 128 ];
   };

}  // namespace example

template<>
struct tao::pq::parameter_traits< example::fields >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const example::fields& fields )
      : tao::pq::parameter_traits< int >( std::get< 1 >( fields ) )
   {}
};

template<>
struct tao::pq::parameter_traits< std::tuple< const example::sql_only& > >
   : tao::pq::parameter_traits< tao::pq::binary_parameter >
{
   explicit parameter_traits( const std::tuple< const example::sql_only& >& input )
      : tao::pq::parameter_traits< tao::pq::binary_parameter >( std::get< 0 >( input ).data )
   {}
};

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< example::bit_field > = true;

// Borrow the bit-field copy stored in the aggregate adapter.
template<>
struct tao::pq::parameter_traits< example::bit >
   : tao::pq::parameter_traits< bool >
{
   static constexpr bool self_contained = false;
   const example::bit& bit;

   explicit parameter_traits( const example::bit& v )
      : tao::pq::parameter_traits< bool >( v == example::bit::on ),
        bit( v )
   {}

   template< std::size_t I >
   [[nodiscard]] auto value() const noexcept -> const char*
   {
      return ( bit == example::bit::on ) ? "TRUE" : "FALSE";
   }
};

template< typename T, typename Id >
inline constexpr bool tao::pq::is_aggregate< example::entry< T, Id > > = true;

template<>
inline constexpr bool tao::pq::is_aggregate< example::buffers > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< example::default_reference > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< example::wide_record > = true;

namespace
{
   using namespace tao::pq::test;
   using example::const_input;
   using example::entry;
   using example::record;
   using tao::pq::oid;
   using tao::pq::parameter_traits;
   using tao::pq::parameter_type;
   using tao::pq::result_type;

   static_assert( check_scalar_serialization< record< std::tuple< const example::sql_only& > >, false, false >() );
   static_assert( check_argument< record< example::sql_only >, calls{} >() );
   static_assert( check_argument< record< example::rvalue_only >, calls{} >() );
   static_assert( check_argument< record< tao::pq::parameter<> >, calls{} >() );
   static_assert( check_single_component< record, example::throwing_metadata >() );
   static_assert( check_parameter_adapter< entry< int&, int& > >() );
   static_assert( parameter_type< entry< const std::string&, int& > > );
   static_assert( !result_type< entry< const std::string&, int& > > );
   static_assert( parameter_type< entry< char[ 8 ] >& > );
   static_assert( !result_type< entry< char[ 8 ] > > );
   static_assert( parameter_traits< entry< char[ 4096 ] > >::columns == 2 );
   static_assert( parameter_traits< entry< const char[ 8 ] > >::columns == 2 );
   static_assert( !parameter_type< entry< int[ 4 ] > > );
   static_assert( !result_type< entry< int[ 4 ] > > );
   static_assert( parameter_traits< entry< example::buffers > >::columns == 8 );
   static_assert( !result_type< example::buffers > );
   static_assert( parameter_traits< example::default_reference >::columns == 2 );
   static_assert( parameter_traits< entry< char[ 8 ], example::immovable > >::columns == 2 );
   static_assert( parameter_traits< example::wide_record >::columns == 99 );

   void check_singleton()
   {
      using input = record< oid >;
      using traits = parameter_traits< input >;
      using members = std::tuple< const oid& >;
      static_assert( check_scalar_arguments< input >() );
      static_assert( check_single_component< record, oid >() );
      static_assert( check_parameter_adapter< input >() );
      static_assert( check_parameter_adapter< std::optional< input > >() );
      static_assert( !result_type< input > );
      static_assert( !std::is_convertible_v< const input&, traits > );
      static_assert( std::is_nothrow_constructible_v< traits, const input& > == std::is_nothrow_constructible_v< parameter_traits< members >, const members& > );
      static_assert( parameter_traits< std::vector< input > >::type< 0 >() == oid::oid_array );
      check_plain_text( input{ oid::int4 }, "23", oid::oid );
      check_encoding( std::optional< input >{}, std::array{ column{ oid::oid, 0, 0, {}, R"(\N)" } }, "NULL" );
      check_encoding( std::vector< input >{ { oid::int4 }, { oid::text } }, std::array{ plain_text_column( "{23,25}", oid::oid_array ) }, R"("{23,25}")" );

      using text = record< std::string >;
      static_assert( check_single_component< record, std::string >() );
      const text label{ "NULL" };
      TEST_ASSERT( parameter_traits< text >( label ).value< 0 >() == label.value.c_str() );
      check_encoding( label, literal_null, R"("NULL")" );
      check_invalid_text( text{ std::string( "a\0b", 3 ) } );
   }

   void check_access()
   {
      // Even an rvalue aggregate exposes its ordinary members by const reference.
      using input = entry< example::optional_value, const_input >;
      static_assert( check_argument< input&, all_calls, 2 >() );
      static_assert( check_argument< const input&, all_calls, 2 >() );
      static_assert( check_argument< input&&, all_calls, 2 >() );
      static_assert( check_argument< const input&&, all_calls, 2 >() );
      static_assert( check_array< input, false >() );
      static_assert( parameter_traits< input >::self_contained );
      input v{ {}, { 55 } };
      constexpr std::array expected{ plain_text_column( "42" ), plain_text_column( "55" ) };
      check_encoding( v, expected );
      check_encoding( std::move( v ), expected );
      TEST_ASSERT( v.value.number == 55 );

      const_input x;
      const entry< const const_input&, const_input& > refs{ x, x };
      check_encoding( refs, std::array{ plain_text_column( "13" ), plain_text_column( "42" ) } );
   }

   void check_tuple_customization()
   {
      const entry< int, const_input > row{ {}, 17 };
      static_assert( std::same_as< decltype( tao::pq::internal::tie_aggregate( row ) ), example::fields > );
      static_assert( check_argument< decltype( row )&, all_calls, 2 >() );
      check_encoding( row, std::array{ plain_text_column( "42" ), plain_text_column( "17" ) } );

      const example::fields fields{ row.id, row.value };
      check_plain_text( fields, "17" );
      check_plain_text( record< example::fields >{ fields }, "17" );
   }

   void check_nested()
   {
      // One member can supply several columns with different metadata and COPY support.
      using single = record< example::mixed >;
      using input = entry< single, oid >;
      static_assert( check_single_component< record, example::mixed >() );
      static_assert( check_argument< const single&, sql_only_calls, 2 >() );
      static_assert( check_argument< const input&, sql_only_calls, 3 >() );
      static_assert( check_array< single, false >() );
      static_assert( check_array< input, false >() );
      static_assert( !parameter_traits< input >::self_contained );
      static_assert( check_forwarding< input, 0, oid >() );
      static_assert( check_forwarding< input, 1, single >() );

      const input row{ oid::text, { example::mixed{} } };
      check_encoding( row.value, mixed_columns );
      check_encoding( row, std::array{ plain_text_column( "25", oid::oid ), mixed_columns[ 0 ], mixed_columns[ 1 ] } );
   }

   void check_bit_fields()
   {
      using example::bit;
      using example::bit_field;
      static_assert( check_parameter_adapter< bit_field >() );
      using tuple_traits = parameter_traits< std::tuple< bit > >;
      static_assert( std::is_copy_constructible_v< tuple_traits > );
      static_assert( !std::is_convertible_v< const parameter_traits< bit_field >&, const tuple_traits& > );
      static_assert( !parameter_traits< bit_field >::self_contained );
      bit_field flag{ bit::on };
      const parameter_traits< bit_field > saved( flag );
      flag.value = bit::off;
      check_column< 0 >( saved, plain_text_column( "TRUE" ) );
      check_element( saved, "TRUE" );

      const std::string name = "test";
      example::flags input{ 42, 7, name, -12 };
      const auto members = tao::pq::internal::tie_aggregate( input );
      static_assert( std::same_as< decltype( members ), const std::tuple< const int&, unsigned int, const std::string&, int > > );
      const parameter_traits< example::flags > traits( input );
      input.mode = 0;
      input.offset = 0;
      TEST_ASSERT( &std::get< 0 >( members ) == &input.id );
      TEST_ASSERT( std::get< 1 >( members ) == 7 );
      TEST_ASSERT( &std::get< 2 >( members ) == &name );
      TEST_ASSERT( std::get< 3 >( members ) == -12 );
      check_column< 1 >( traits, plain_text_column( "7" ) );
      check_column< 3 >( traits, plain_text_column( "-12" ) );
   }

   void check_buffers()
   {
      using example::bit;
      using traits = parameter_traits< example::buffers >;
      static_assert( check_parameter_adapter< example::buffers >() );
      static_assert( !std::is_nothrow_constructible_v< traits, example::buffers& > );
      int id = 42;
      int detail = 43;
      const std::string name = "test";
      example::buffers input{ "a", id, "1234567", { detail, name }, bit::on, "bc" };
      constexpr std::array columns{
         plain_text_column( "a" ), plain_text_column( "42" ), plain_text_column( "1234567" ), plain_text_column( "43" ), plain_text_column( "test" ), plain_text_column( "TRUE" ), plain_text_column( "bc" )
      };
      check_encoding( input, columns );
      const traits values( input );
      input.enabled = bit::off;
      TEST_ASSERT( values.value< 0 >() == input.first );
      TEST_ASSERT( values.value< 2 >() == input.second );
      TEST_ASSERT( values.value< 4 >() == name.c_str() );
      check_column< 5 >( values, columns[ 5 ] );
      TEST_ASSERT( values.value< 6 >() == input.last );
      check_invalid_text( std::as_const( input ) );

      // Only the buffer needs mutable access. Its sibling must still select the const overload.
      entry< char[ 4 ], const_input > row{ {}, "a" };
      constexpr std::array expected{ plain_text_column( "42" ), plain_text_column( "a" ) };
      check_encoding( row, expected );
      check_encoding( std::move( row ), expected );
      check_invalid_text( std::as_const( row ) );
      const record< char ( & )[ 4 ] > ref{ row.value };
      check_encoding( ref, std::array{ plain_text_column( "a" ) }, R"("a")" );
      row.value[ 1 ] = row.value[ 2 ] = row.value[ 3 ] = 'b';
      check_invalid_text( row );
      check_invalid_text( ref );

      check_encoding( entry< char[ 8 ], example::immovable >{ example::immovable( 42 ), "a" }, expected );
   }
}  // namespace

auto main() -> int
{
   check_singleton();
   tao::pq::test::check_number_serialization< example::record >();
   check_access();
   check_tuple_customization();
   check_nested();
   check_bit_fields();
   check_buffers();
}
