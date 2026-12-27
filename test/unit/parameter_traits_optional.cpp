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
#include <type_traits>
#include <utility>

#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/parameter_traits_optional.hpp>

namespace
{
   using namespace std::string_view_literals;
   using namespace tao::pq::test;
   using tao::pq::oid;
   using tao::pq::parameter_traits;

   template< typename T, std::size_t N >
   void check_optional( const std::optional< T >& some,
                        const std::array< column, N >& present,
                        const std::array< column, N >& absent,
                        const std::optional< std::string_view > element = std::nullopt )
   {
      static_assert( check_single_component< std::optional, T >() );
      TEST_ASSERT( some.has_value() );
      check_encoding( *some, present, element );
      check_encoding( some, present, element );
      check_encoding( std::optional< T >{}, absent, element ? std::optional{ "NULL"sv } : std::nullopt );
   }

   template< typename T >
   void check_text()
   {
      using input = std::optional< T >;
      using traits = parameter_traits< input >;
      static_assert( check_scalar_arguments< input >() );
      static_assert( check_argument< volatile input&, calls{} >() );
      static_assert( std::is_nothrow_constructible_v< traits, std::nullopt_t > );
      static_assert( std::is_copy_constructible_v< traits > && std::is_move_constructible_v< traits > );

      // An implicit optional can hide a temporary string or lose the array bound.
      static_assert( !std::is_constructible_v< traits, T& > );
      static_assert( !std::is_constructible_v< traits, const T& > );
      static_assert( !std::is_constructible_v< traits, decltype( "a\0b" ) > );
      static_assert( !std::is_constructible_v< traits, std::optional< const char* > > );

      check_optional( input{ T{} }, empty_text, untyped_null, R"("")" );
      check_optional( input{ "NULL" }, literal_null, untyped_null, R"("NULL")" );
      check_invalid_text( input( std::in_place, "a\0b", 3 ) );
   }

   void check_oid()
   {
      using input = std::optional< oid >;
      static_assert( check_scalar_arguments< input >() );
      static_assert( parameter_traits< input >::type< 0 >() == oid::oid );
      constexpr std::array zero{ plain_text_column( "0", oid::oid ) };
      constexpr std::array absent{ column{ oid::oid, 0, 0, std::nullopt, R"(\N)" } };
      check_optional( input{ oid::invalid }, zero, absent, "0" );
   }

   template< bool supports_array, bool supports_copy >
   void check_serialization()
   {
      using number = example::number< supports_array, supports_copy >;
      using input = std::optional< number >;
      static_assert( check_scalar_serialization< number, supports_array, supports_copy >() );
      static_assert( check_scalar_serialization< input, supports_array, supports_copy >() );
      std::array present{ plain_text_column( "42" ) };
      auto absent = untyped_null;
      if constexpr( !supports_copy ) {
         present[ 0 ].copy.reset();
         absent[ 0 ].copy.reset();
      }
      check_optional( input{ number{ 42 } }, present, absent, supports_array ? std::optional{ "42"sv } : std::nullopt );
   }

   void check_mixed()
   {
      using input = std::optional< example::mixed >;
      using traits = parameter_traits< input >;
      static_assert( check_argument< const input&, sql_only_calls, 2 >() );
      static_assert( check_array< input, false >() );
      static_assert( !traits::self_contained && !std::is_move_constructible_v< traits > );
      static_assert( traits::type< 0 >() == oid::bytea );
      static_assert( !noexcept( traits::format< 1 >() ) && !constant_format< traits, 1 > );

      constexpr std::array absent{
         column{ oid::bytea, 0, 0, {}, {} },
         column{ oid::invalid, 1, 0, {}, R"(\N)" }
      };
      check_optional( input{ std::in_place }, mixed_columns, absent );
   }

   void check_construction()
   {
      const std::optional< char > invalid( '\0' );
      check_invalid_text( invalid );

      using rvalue = std::optional< example::rvalue_only >;
      static_assert( check_single_component< std::optional, example::rvalue_only >() );
      static_assert( check_argument< rvalue&, calls{} >() );
      static_assert( check_argument< const rvalue&, calls{} >() );
      static_assert( check_argument< rvalue&&, direct_calls >() );
      static_assert( check_argument< const rvalue&&, calls{} >() );
      static_assert( check_array< rvalue, false >() );
      check_plain_text( rvalue{ std::in_place }, "42" );
      check_encoding( rvalue{}, untyped_null, "NULL" );

      // A mutable lvalue uses const access. A deleted inner rvalue constructor
      // also leaves the optional's const-reference constructor available.
      using fallback = std::optional< example::const_input >;
      static_assert( check_scalar_arguments< fallback >() );
      static_assert( check_single_component< std::optional, example::const_input >() );
      fallback x( std::in_place );
      check_plain_text( x, "42" );
      check_plain_text( std::move( x ), "42" );

      using input = std::optional< example::optional_value >;
      using traits = parameter_traits< input >;
      static_assert( check_single_component< std::optional, example::optional_value >() );
      static_assert( std::is_nothrow_constructible_v< traits, const input& > );
      static_assert( !std::is_nothrow_constructible_v< traits, input&& > );
      check_encoding( input{}, untyped_null, "NULL" );
      input v{ example::optional_value{ 42 } };
      check_plain_text( v, "42" );
      TEST_ASSERT( v->number == 42 );
      check_plain_text( std::move( v ), "42" );
      TEST_ASSERT( v->number == 0 );
      try {
         (void)traits( input{ example::optional_value{ -1 } } );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& e ) {
         TEST_ASSERT( e.what() == "negative value"sv );
      }
   }

#if __cpp_lib_optional >= 202506L
   void check_references()
   {
      // Both rvalue constructors of the referent's traits are deleted.
      using input = std::optional< example::const_input& >;
      static_assert( check_scalar_arguments< input >() );
      example::const_input x;
      const input ref{ x };
      check_plain_text( ref, "13" );
      check_plain_text( input{ x }, "13" );
      check_plain_text( std::optional< const example::const_input& >{ x }, "42" );
      check_encoding( input{}, untyped_null, "NULL" );

      // Only the lvalue conversion is non-throwing and preserves the value.
      using reference = std::optional< example::optional_value& >;
      static_assert( std::is_nothrow_constructible_v< parameter_traits< reference >, reference&& > );
      example::optional_value v{ 42 };
      check_plain_text( reference{ v }, "42" );
      TEST_ASSERT( v.number == 42 );
   }
#endif

   static_assert( check_single_component< std::optional, example::throwing_metadata >() );

   using int_traits = parameter_traits< std::optional< int > >;
   static_assert( !std::is_constructible_v< int_traits, double > );
   static_assert( !std::is_constructible_v< int_traits, std::optional< double > > );
   constexpr std::optional< int > value = 42;
   constexpr int_traits present( value );
   constexpr int_traits absent( std::nullopt );
   static_assert( std::string_view( present.value< 0 >() ) == "42" );
   static_assert( absent.value< 0 >() == nullptr );
}  // namespace

auto main() -> int
{
   check_text< std::string >();
   check_text< std::string_view >();
   check_oid();
   check_serialization< false, false >();
   check_serialization< false, true >();
   check_serialization< true, false >();
   check_serialization< true, true >();
   check_mixed();
   check_construction();
#if __cpp_lib_optional >= 202506L
   check_references();
#endif
}
