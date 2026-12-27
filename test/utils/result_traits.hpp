// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_RESULT_TRAITS_HPP
#define SRC_TEST_RESULT_TRAITS_HPP

#include "macros.hpp"

#include <concepts>
#include <cstddef>
#include <iostream>
#include <optional>
#include <source_location>
#include <utility>
#include <vector>

#include <tao/pq/exception.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/result_traits.hpp>
#include <tao/pq/result_traits_array.hpp>
#include <tao/pq/result_traits_optional.hpp>
#include <tao/pq/row.hpp>
#include <tao/pq/table_reader.hpp>
#include <tao/pq/table_row.hpp>

namespace tao::pq::test
{
   enum class conversion
   {
      direct,
      nullable_direct,
      composite,
      query_only
   };

   enum class lifetime
   {
      self_contained,
      borrowed
   };

   template< typename T >
   concept nullable_result = requires { result_traits< T >::null(); };

   template< typename source_t, typename T, bool expected >
   consteval auto check_as() -> bool
   {
      if constexpr( expected ) {
         return requires {
            { std::declval< source_t >().template as< T >() } -> std::same_as< T >;
         };
      }
      return !requires { std::declval< source_t >().template as< T >(); };
   }

   template< typename T, conversion conversion_kind, lifetime storage, std::size_t expected_columns = 1 >
   consteval auto check_result() -> bool
   {
      constexpr bool text = conversion_kind == conversion::direct || conversion_kind == conversion::nullable_direct;
      constexpr bool copy = conversion_kind != conversion::query_only;
      constexpr bool owns = storage == lifetime::self_contained;
      static_assert( result_type< T > );
      static_assert( result_type_direct< T > == text );
      static_assert( result_type_composite< T > == !text );
      static_assert( result_traits_size< T > == expected_columns );
      static_assert( result_traits_self_contained< T > == owns );
      static_assert( self_contained_result_type< T > == owns );

      // Row conversions handle NULL inside from(), even if the traits declare null().
      if constexpr( text ) {
         static_assert( requires( const char* value ) {
            { result_traits< T >::from( value ) } -> std::same_as< T >;
         } );
         static_assert( nullable_result< T > == ( conversion_kind == conversion::nullable_direct ) );
         if constexpr( conversion_kind == conversion::nullable_direct ) {
            static_assert( std::same_as< decltype( result_traits< T >::null() ), T > );
         }
      }

      static_assert( check_as< const result&, T, true >() );
      static_assert( check_as< const result&&, T, owns >() );
      static_assert( check_as< const row&, T, true >() );
      static_assert( check_as< const table_row&, T, copy >() );
      static_assert( check_as< const field&, T, expected_columns == 1 >() );
      static_assert( check_as< const table_field&, T, copy && expected_columns == 1 >() );
      static_assert( requires( const row& r ) {
         { r.get< T >( 0 ) } -> std::same_as< T >;
      } );
      if constexpr( copy ) {
         static_assert( requires( const table_row& r ) {
            { r.get< T >( 0 ) } -> std::same_as< T >;
         } );
      }
      else {
         static_assert( !requires( const table_row& r ) { r.get< T >( 0 ); } );
      }
      return true;
   }

   // For storable values, distinguish decoding one SQL array from collecting rows.
   template< typename T >
   consteval auto check_vector() -> bool
   {
      using values = std::vector< T >;
      constexpr bool owns = self_contained_result_type< T >;
      constexpr bool copy = requires( const table_row& r ) { r.as< T >(); };
      static_assert( result_type< values > == ( result_type_direct< T > && owns ) );
      static_assert( requires( const result& rows ) {
         { rows.as_container< values >() } -> std::same_as< values >;
         { rows.vector< T >() } -> std::same_as< values >;
      } );
      static_assert( requires( const result& rows ) { std::move( rows ).as_container< values >(); } == owns );
      static_assert( requires( const result& rows ) { std::move( rows ).vector< T >(); } == owns );
      static_assert( requires( table_reader& reader ) { reader.as_container< values >(); } == ( copy && owns ) );
      static_assert( requires( table_reader& reader ) { reader.vector< T >(); } == ( copy && owns ) );
      return true;
   }

   template< typename T, conversion conversion_kind, lifetime storage, std::size_t expected_columns = 1 >
   consteval auto check_with_optional() -> bool
   {
      using wrapped = std::optional< T >;
      constexpr auto kind = conversion_kind == conversion::direct ? conversion::nullable_direct : conversion_kind;
      static_assert( check_result< T, conversion_kind, storage, expected_columns >() );
      static_assert( check_result< wrapped, kind, storage, expected_columns >() );
      static_assert( check_vector< T >() );
      static_assert( check_vector< wrapped >() );
      static_assert( requires {
         { result_traits< wrapped >::null() } noexcept -> std::same_as< wrapped >;
      } );
      return true;
   }

   template< typename T >
   void check_invalid_conversion( const char* input, const std::source_location location = std::source_location::current() )
   {
      try {
         (void)result_traits< T >::from( input );
      }
      catch( const conversion_error& ) {
         return;
      }
      std::cerr << location.function_name() << " at " << location.file_name() << ':' << location.line() << " accepted [" << input << "]\n";
      TEST_FAILED;
   }

}  // namespace tao::pq::test

#endif
