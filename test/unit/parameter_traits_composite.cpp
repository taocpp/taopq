// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/parameter_traits.hpp"
#include "utils/parameter_types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/parameter_traits_aggregate.hpp>
#include <tao/pq/parameter_traits_array.hpp>
#include <tao/pq/parameter_traits_optional.hpp>
#include <tao/pq/parameter_traits_pair.hpp>
#include <tao/pq/parameter_traits_tuple.hpp>

namespace example
{
   struct invalid_serialization
   {};
}  // namespace example

template<>
struct tao::pq::parameter_traits< example::invalid_serialization >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( example::invalid_serialization )
      : tao::pq::parameter_traits< int >( 1 )
   {}

   template< std::size_t I >
   void element( std::string& ) const = delete;

   template< std::size_t I >
   auto copy_to( std::string& ) const -> int;
};

namespace
{
   using namespace std::string_view_literals;
   using namespace tao::pq::test;
   using example::const_input;
   using example::converted;
   using example::incomplete_copy;
   using example::invalid_serialization;
   using example::optional_value;
   using example::rvalue_only;
   using tao::pq::oid;
   using tao::pq::parameter_traits;

   static_assert( check_argument< std::tuple<>, calls{} >() );
   static_assert( !tao::pq::parameter_type< std::pair< int, tao::pq::parameter<> > > );
   static_assert( !tao::pq::parameter_type< std::tuple< tao::pq::parameter<> > > );

   static_assert( check_parameter_adapter< std::pair< converted< std::string >, int > >() );
   static_assert( check_parameter_adapter< std::pair< int, example::record< oid > > >() );
   static_assert( check_parameter_adapter< std::tuple< int, converted< std::string > > >() );
   static_assert( check_parameter_adapter< std::tuple< example::record< oid >, int > >() );

   static_assert( check_scalar_serialization< invalid_serialization, false, false >() );
   static_assert( check_scalar_serialization< std::optional< invalid_serialization >, false, false >() );
   static_assert( check_scalar_serialization< converted< invalid_serialization >, false, false >() );

   // The first field supports COPY. The last field determines whether the row does.
   static_assert( check_argument< const incomplete_copy&, sql_only_calls, 2 >() );
   static_assert( check_argument< const converted< incomplete_copy >&, sql_only_calls, 2 >() );
   static_assert( check_argument< const std::optional< incomplete_copy >&, sql_only_calls, 2 >() );
   static_assert( check_argument< const std::pair< int, incomplete_copy >&, sql_only_calls, 3 >() );

   template< bool supports_array, bool supports_copy >
   using nested = std::tuple< int, std::pair< int, std::optional< example::number< supports_array, supports_copy > > > >;

   static_assert( check_argument< const nested< false, false >&, sql_only_calls, 3 >() );
   static_assert( check_argument< const nested< true, false >&, sql_only_calls, 3 >() );
   static_assert( check_argument< const nested< false, true >&, all_calls, 3 >() );
   static_assert( check_argument< const nested< true, true >&, all_calls, 3 >() );

   constexpr std::array numbers{ plain_text_column( "44" ), plain_text_column( "55" ) };

   template< template< typename... > class product >
   void check_construction()
   {
      // Converting just the integer can leave the traits borrowing a temporary copy of the string.
      using text = product< std::string, long >;
      using other = product< std::string, int >;
      static_assert( std::is_constructible_v< parameter_traits< text >, const text& > );
      static_assert( !std::is_constructible_v< parameter_traits< text >, const other& > );
      static_assert( !std::is_constructible_v< parameter_traits< text >, other&& > );
      static_assert( !std::is_constructible_v< parameter_traits< product< int, int > >, product< double, int > > );

      using input = product< int, optional_value >;
      using traits = parameter_traits< input >;
      static_assert( check_argument< input&, all_calls, 2 >() );
      static_assert( check_argument< const input&, all_calls, 2 >() );
      static_assert( check_argument< input&&, all_calls, 2 >() );
      static_assert( check_argument< const input&&, all_calls, 2 >() );
      static_assert( check_array< input, false >() );
      static_assert( traits::self_contained && !std::is_move_constructible_v< traits > );
      static_assert( !std::is_convertible_v< input, traits > );
      static_assert( !std::is_nothrow_constructible_v< traits, input&& > );

      input v{ 44, optional_value{ 55 } };
      check_encoding( v, numbers );
      TEST_ASSERT( std::get< 1 >( v ).number == 55 );
      check_encoding( std::move( v ), numbers );
      TEST_ASSERT( std::get< 1 >( v ).number == 0 );
      try {
         (void)traits( input{ 44, optional_value{ -1 } } );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& e ) {
         TEST_ASSERT( e.what() == "negative value"sv );
      }

      using rvalue = product< int, rvalue_only >;
      static_assert( check_argument< rvalue&, calls{} >() );
      static_assert( check_argument< const rvalue&, calls{} >() );
      static_assert( check_argument< rvalue&&, direct_calls, 2 >() );
      static_assert( check_argument< const rvalue&&, calls{} >() );
      check_encoding( rvalue{ 44, rvalue_only{} }, std::array{ plain_text_column( "44" ), plain_text_column( "42" ) } );
   }

   template< template< typename... > class product >
   void check_access()
   {
      // The deleted rvalue constructor of the first component forces const access to both.
      static_assert( check_argument< product< const_input, rvalue_only >, calls{} >() );
      product< const_input, optional_value > v{ const_input{}, optional_value{ 55 } };
      constexpr std::array expected{ plain_text_column( "42" ), plain_text_column( "55" ) };
      check_encoding( v, expected );
      check_encoding( std::move( v ), expected );
      TEST_ASSERT( std::get< 1 >( v ).number == 55 );

      // Const on the wrapper leaves each reference's qualification intact.
      const_input x;
      const product< const_input&, const const_input& > refs{ x, x };
      check_encoding( refs, std::array{ plain_text_column( "13" ), plain_text_column( "42" ) } );
   }

   template< template< typename... > class product >
   void check_buffers()
   {
      using buffers = std::array< char[ 4 ], 1 >;
      constexpr std::array expected{ plain_text_column( "42" ), plain_text_column( R"({"a"})" ) };

      // The buffer must not prevent forwarding a sibling that accepts rvalues.
      using input = product< optional_value, buffers >;
      static_assert( check_argument< input&&, all_calls, 2 >() );
      input v{ optional_value{ 42 }, buffers{ "a" } };
      check_encoding( v, expected );
      TEST_ASSERT( std::get< 0 >( v ).number == 42 );
      check_invalid_text( std::as_const( v ) );
      check_encoding( std::move( v ), expected );
      TEST_ASSERT( std::get< 0 >( v ).number == 0 );

      // A deleted rvalue constructor forces const access to the sibling only.
      using fallback = product< const_input, buffers >;
      static_assert( check_argument< fallback&&, all_calls, 2 >() );
      fallback x{ const_input{}, buffers{ "a" } };
      check_encoding( x, expected );
      check_invalid_text( std::as_const( x ) );
      check_encoding( std::move( x ), expected );
   }

   void check_singleton()
   {
      using single = std::tuple< optional_value >;
      using storage = std::tuple< parameter_traits< optional_value > >;
      static_assert( check_single_component< std::tuple, optional_value >() );
      static_assert( check_scalar_arguments< single >() );
      static_assert( std::is_nothrow_constructible_v< parameter_traits< single >, const single& > == noexcept( std::make_from_tuple< storage >( std::declval< const single& >() ) ) );
      static_assert( !std::is_nothrow_constructible_v< parameter_traits< single >, single&& > );
      static_assert( !std::is_convertible_v< single, parameter_traits< single > > );

      // The element traits also accept the entire tuple and would encode it as -1.
      const single input{ optional_value{ 11 } };
      check_plain_text( input, "11" );
      check_plain_text( single{ optional_value{ 22 } }, "22" );
      optional_value value{ 33 };
      check_plain_text( std::tie( value ), "33" );
      TEST_ASSERT( value.number == 33 );

      using text_traits = parameter_traits< std::tuple< std::string > >;
      static_assert( !std::is_constructible_v< text_traits, const std::string& > );
      static_assert( !std::is_constructible_v< text_traits, std::tuple< std::string& > > );
      static_assert( check_single_component< std::tuple, std::string >() );
      check_encoding( std::tuple{ std::string( "NULL" ) }, literal_null, R"("NULL")" );

      using rvalue = std::tuple< rvalue_only >;
      static_assert( check_argument< rvalue, direct_calls >() );
      static_assert( check_array< rvalue, false >() );
      check_plain_text( rvalue{}, "42" );
   }

   void check_nested()
   {
      using pair = std::pair< int, optional_value >;
      using storage = std::pair< parameter_traits< int >, parameter_traits< optional_value > >;
      static_assert( std::is_nothrow_constructible_v< parameter_traits< pair >, const pair& > == std::is_nothrow_constructible_v< storage, const pair& > );
      static_assert( parameter_traits< std::pair< int, std::string_view > >::self_contained );

      // One element can still span multiple columns.
      using single = std::tuple< pair >;
      static_assert( check_single_component< std::tuple, pair >() );
      static_assert( check_array< single, false >() );
      check_encoding( single{ pair{ 44, optional_value{ 55 } } }, numbers );

      using borrowed = std::pair< std::tuple< int, const std::string& >, std::optional< pair > >;
      static_assert( check_argument< const borrowed&, all_calls, 4 >() );
      static_assert( !parameter_traits< borrowed >::self_contained );
      const std::string text = "NULL";
      const borrowed row{ { 11, text }, pair{ 44, optional_value{ 55 } } };
      check_encoding( row, std::array{ plain_text_column( "11" ), literal_null[ 0 ], numbers[ 0 ], numbers[ 1 ] } );
   }

   void check_mixed()
   {
      using pair = std::pair< oid, example::mixed >;
      using tuple = std::tuple< std::string_view, pair, std::optional< int > >;
      static_assert( check_argument< const pair&, sql_only_calls, 3 >() );
      static_assert( check_argument< const tuple&, sql_only_calls, 5 >() );
      static_assert( check_array< pair, false >() );
      static_assert( check_array< tuple, false >() );
      static_assert( !parameter_traits< pair >::self_contained && !parameter_traits< tuple >::self_contained );
      static_assert( check_forwarding< pair, 0, oid >() );
      static_assert( check_forwarding< pair, 1, example::mixed >() );
      static_assert( check_forwarding< tuple, 0, std::string_view >() );
      static_assert( check_forwarding< tuple, 1, pair >() );
      static_assert( check_forwarding< tuple, 4, std::optional< int > >() );

      const pair p{ oid::int4, example::mixed{} };
      constexpr auto id = plain_text_column( "23", oid::oid );
      check_encoding( p, std::array{ id, mixed_columns[ 0 ], mixed_columns[ 1 ] } );
      check_encoding( tuple{ "NULL", p, std::nullopt }, std::array{ literal_null[ 0 ], id, mixed_columns[ 0 ], mixed_columns[ 1 ], untyped_null[ 0 ] } );
   }
}  // namespace

auto main() -> int
{
   check_construction< std::pair >();
   check_construction< std::tuple >();
   check_access< std::pair >();
   check_access< std::tuple >();
   check_buffers< std::pair >();
   check_buffers< std::tuple >();
   check_singleton();
   tao::pq::test::check_number_serialization< std::tuple >();
   check_nested();
   check_mixed();
}
