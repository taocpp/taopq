// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_PARAMETER_TRAITS_HPP
#define SRC_TEST_PARAMETER_TRAITS_HPP

#include "macros.hpp"
#include "parameter_types.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <iostream>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq/nonblocking_copy.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/parameter_traits_array.hpp>
#include <tao/pq/table_writer.hpp>

namespace tao::pq::test
{
   struct calls
   {
      bool direct;
      bool bind;
      bool copy;
   };

   inline constexpr calls all_calls{ .direct = true, .bind = true, .copy = true };
   inline constexpr calls direct_calls{ .direct = true, .bind = false, .copy = true };
   inline constexpr calls sql_only_calls{ .direct = true, .bind = true, .copy = false };

   template< typename T, calls Expected, std::size_t Columns = 1 >
   consteval auto check_argument() -> bool
   {
      if constexpr( Expected.direct || Expected.bind ) {
         static_assert( parameter_traits< std::decay_t< T > >::columns == Columns );
      }
      static_assert( parameter_type_direct< T > == Expected.direct );
      static_assert( parameter_type< T > == Expected.direct );
      static_assert( requires( parameter<>& p ) { p.bind( std::declval< T >() ); } == Expected.bind );
      static_assert( requires( table_writer& w ) { w.insert( std::declval< T >() ); } == Expected.copy );
      static_assert( requires( nonblocking_table_writer& w ) { w.insert( std::declval< T >() ); } == Expected.copy );
      return true;
   }

   template< typename T >
   consteval auto check_parameter_adapter() -> bool
   {
      using traits = parameter_traits< T >;
      static_assert( parameter_type_direct< const T& > );
      static_assert( !std::is_copy_constructible_v< traits > );
      static_assert( !std::is_move_constructible_v< traits > );
      static_assert( !std::is_copy_assignable_v< traits > );
      static_assert( !std::is_move_assignable_v< traits > );
      return true;
   }

   template< typename T, bool Expected >
   consteval auto check_array() -> bool
   {
      static_assert( parameter_type< std::vector< T > > == Expected );
      static_assert( requires( const std::vector< T >& v ) { pq::as_array( v ); } == Expected );
      return true;
   }

   template< typename T, bool ArrayElement = true >
   consteval auto check_scalar_arguments() -> bool
   {
      static_assert( parameter_type< T > );
      static_assert( check_argument< T&, all_calls >() );
      static_assert( check_argument< const T&, all_calls >() );
      static_assert( check_argument< T&&, all_calls >() );
      static_assert( check_argument< const T&&, all_calls >() );
      static_assert( check_array< T, ArrayElement >() );
      return true;
   }

   template< typename T, oid Type, bool SelfContained >
   consteval auto check_text_traits() -> bool
   {
      using traits = parameter_traits< T >;
      static_assert( traits::columns == 1 );
      static_assert( traits::self_contained == SelfContained );
      static_assert( traits::template type< 0 >() == Type );
      static_assert( traits::template format< 0 >() == 0 );
      static_assert( traits::template length< 0 >() == 0 );
      static_assert( noexcept( traits::template type< 0 >() ) );
      static_assert( noexcept( traits::template format< 0 >() ) );
      static_assert( noexcept( traits::template length< 0 >() ) );
      static_assert( noexcept( std::declval< const traits& >().template value< 0 >() ) );
      static_assert( !std::is_convertible_v< const T&, traits > );
      return true;
   }

   template< oid Type, typename T >
   void check_owned_text( const T& input, const std::string_view expected )
   {
      using traits = parameter_traits< T >;
      static_assert( check_text_traits< T, Type, true >() );
      static_assert( !std::is_nothrow_constructible_v< traits, const T& > );

      // Check the copy after both the input and the original traits are gone.
      std::optional< traits > copy;
      {
         const T source( input );
         const traits original( source );
         copy.emplace( original );
      }
      TEST_ASSERT( copy->template value< 0 >() == expected );
      const traits moved( std::move( *copy ) );
      copy.reset();
      TEST_ASSERT( moved.template value< 0 >() == expected );
   }

   struct column
   {
      oid type;
      int format;
      int length;
      std::optional< std::string_view > value;  // Disengaged for SQL NULL.
      std::optional< std::string_view > copy;   // Disengaged if unsupported.
   };

   [[nodiscard]] constexpr auto plain_text_column( const std::string_view text, const oid type = oid::invalid ) -> column
   {
      return { type, 0, 0, text, text };
   }

   inline constexpr std::array untyped_null{ column{ oid::invalid, 0, 0, std::nullopt, R"(\N)" } };
   inline constexpr std::array empty_text{ plain_text_column( "" ) };
   inline constexpr std::array literal_null{ plain_text_column( "NULL" ) };

   inline constexpr std::array mixed_columns{
      column{ oid::bytea, 1, 3, std::string_view( "a\0b", 3 ), {} },
      column{ oid::int4, 1, 4, std::string_view( "\0\0\0*", 4 ), "42" }
   };

   template< typename Traits >
   concept writes_element = ( Traits::columns == 1 ) && requires( const Traits& t, std::string& data ) {
      { t.template element< 0 >( data ) } -> std::same_as< void >;
   };

   template< typename Traits, std::size_t I >
   concept writes_copy_field = requires( const Traits& t, std::string& data ) {
      { t.template copy_to< I >( data ) } -> std::same_as< void >;
   };

   template< typename Traits, std::size_t I >
   concept constant_type = requires { typename std::integral_constant< oid, Traits::template type< I >() >; };

   template< typename Traits, std::size_t I >
   concept constant_format = requires { typename std::integral_constant< int, Traits::template format< I >() >; };

   template< typename Outer, std::size_t J, typename Inner, std::size_t I >
   consteval void check_column_forwarding()
   {
      // Static metadata can be used without a value, even if it can throw.
      static_assert( requires { Outer::template type< J >(); } == requires { Inner::template type< I >(); } );
      static_assert( requires { Outer::template format< J >(); } == requires { Inner::template format< I >(); } );
      static_assert( constant_type< Outer, J > == constant_type< Inner, I > );
      static_assert( constant_format< Outer, J > == constant_format< Inner, I > );
      if constexpr( constant_type< Inner, I > ) {
         static_assert( Outer::template type< J >() == Inner::template type< I >() );
      }
      if constexpr( constant_format< Inner, I > ) {
         static_assert( Outer::template format< J >() == Inner::template format< I >() );
      }

      using A = const Inner&;
      using B = const Outer&;
      static_assert( noexcept( std::declval< A >().template type< I >() ) == noexcept( std::declval< B >().template type< J >() ) );
      static_assert( noexcept( std::declval< A >().template format< I >() ) == noexcept( std::declval< B >().template format< J >() ) );
      static_assert( noexcept( std::declval< A >().template value< I >() ) == noexcept( std::declval< B >().template value< J >() ) );
      static_assert( noexcept( std::declval< A >().template length< I >() ) == noexcept( std::declval< B >().template length< J >() ) );
      static_assert( writes_copy_field< Outer, J > == writes_copy_field< Inner, I > );
   }

   template< typename Composite, std::size_t Offset, typename T >
   consteval auto check_forwarding() -> bool
   {
      using outer = parameter_traits< Composite >;
      using inner = parameter_traits< std::decay_t< T > >;
      static_assert( Offset + inner::columns <= outer::columns );
      []< std::size_t... Is >( std::index_sequence< Is... > ) {
         ( check_column_forwarding< outer, Offset + Is, inner, Is >(), ... );
      }( std::make_index_sequence< inner::columns >() );
      return true;
   }

   template< template< typename... > class Wrapper, typename T >
   consteval auto check_single_component() -> bool
   {
      using inner = parameter_traits< std::decay_t< T > >;
      using outer = parameter_traits< Wrapper< T > >;
      static_assert( outer::columns == inner::columns );
      static_assert( outer::self_contained == inner::self_contained );
      static_assert( writes_element< outer > == writes_element< inner > );
      return check_forwarding< Wrapper< T >, 0, T >();
   }

   template< std::size_t I, typename Traits >
   void check_column( const Traits& t, const column& expected )
   {
      static_assert( requires {
         { t.template type< I >() } -> std::same_as< oid >;
         { t.template value< I >() } -> std::same_as< const char* >;
         { t.template length< I >() } -> std::same_as< int >;
         { t.template format< I >() } -> std::same_as< int >;
      } );

      std::cout << "Column " << I << '\n';
      TEST_ASSERT( t.template type< I >() == expected.type );
      const char* value = t.template value< I >();
      TEST_ASSERT( t.template length< I >() == expected.length );
      TEST_ASSERT( t.template format< I >() == expected.format );
      TEST_ASSERT( ( value != nullptr ) == expected.value.has_value() );
      if( value ) {
         if( expected.format == 0 ) {
            TEST_ASSERT( std::string_view( value ) == *expected.value );
         }
         else {
            TEST_ASSERT( expected.length >= 0 );
            TEST_ASSERT( std::string_view( value, static_cast< std::size_t >( expected.length ) ) == *expected.value );
         }
      }

      // Start with nonempty output to distinguish appending from overwriting.
      if constexpr( writes_copy_field< Traits, I > ) {
         TEST_ASSERT( expected.copy.has_value() );
         std::string data = "prefix";
         t.template copy_to< I >( data );
         TEST_ASSERT( data == "prefix" + std::string( *expected.copy ) );
      }
      else {
         TEST_ASSERT( !expected.copy );
      }
   }

   template< typename Traits >
   void check_element( const Traits& t, const std::optional< std::string_view > expected )
   {
      if constexpr( writes_element< Traits > ) {
         TEST_ASSERT( expected.has_value() );
         std::string data = "prefix";
         t.template element< 0 >( data );
         TEST_ASSERT( data == "prefix" + std::string( *expected ) );
      }
      else {
         TEST_ASSERT( !expected );
      }
   }

   template< typename A, std::size_t N >
   void check_encoding( A&& input,
                        const std::array< column, N >& columns,
                        const std::optional< std::string_view > element = std::nullopt,
                        const std::source_location location = std::source_location::current() )
   {
      using traits = parameter_traits< std::decay_t< A > >;
      static_assert( N > 0 && traits::columns == N );
      std::cout << location.function_name() << " at " << location.file_name() << ':' << location.line() << '\n';

      // Keep conversion temporaries alive and access even immovable traits by const reference.
      [ & ]< std::size_t... Is >( const traits& t, std::index_sequence< Is... > ) {
         ( check_column< Is >( t, columns[ Is ] ), ... );
         check_element( t, element );
      }( traits( std::forward< A >( input ) ), std::make_index_sequence< N >() );
   }

   template< typename T, bool Array, bool Copy >
   consteval auto check_scalar_serialization() -> bool
   {
      static_assert( check_argument< const T&, Copy ? all_calls : sql_only_calls >() );
      static_assert( check_array< T, Array >() );
      static_assert( parameter_type< std::vector< std::vector< T > > > == Array );
      if constexpr( Array ) {
         // The array supplies its own COPY encoding even when T cannot.
         static_assert( check_argument< const std::vector< T >&, all_calls >() );
      }
      return true;
   }

   // A single-component wrapper must preserve array and COPY support independently.
   template< template< typename... > class Wrapper >
   void check_number_serialization()
   {
      const auto check = []< bool Array, bool Copy >( const example::number< Array, Copy > value ) {
         using number = example::number< Array, Copy >;
         using input = Wrapper< number >;
         static_assert( check_single_component< Wrapper, number >() );
         static_assert( check_scalar_serialization< input, Array, Copy >() );
         std::array expected{ plain_text_column( "42" ) };
         if constexpr( !Copy ) {
            expected[ 0 ].copy.reset();
         }
         check_encoding( input{ value }, expected, Array ? std::optional{ std::string_view( "42" ) } : std::nullopt );
      };
      check( example::number< false, false >{ 42 } );
      check( example::number< false, true >{ 42 } );
      check( example::number< true, false >{ 42 } );
      check( example::number< true, true >{ 42 } );
   }

   // The SQL value, array element and COPY field have identical text.
   template< typename A >
   void check_plain_text( A&& input,
                          const std::string_view expected,
                          const oid type = oid::invalid,
                          const std::source_location location = std::source_location::current() )
   {
      check_encoding( std::forward< A >( input ), std::array{ plain_text_column( expected, type ) }, expected, location );
   }

   template< typename A >
   void check_invalid_text( A&& input, const std::source_location location = std::source_location::current() )
   {
      try {
         (void)parameter_traits< std::decay_t< A > >( std::forward< A >( input ) );
      }
      catch( const std::invalid_argument& ) {
         return;
      }
      std::cerr << location.function_name() << " at " << location.file_name() << ':' << location.line() << '\n';
      TEST_FAILED;
   }

}  // namespace tao::pq::test

#endif
