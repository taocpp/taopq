// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_AGGREGATE_HPP
#define TAO_PQ_INTERNAL_AGGREGATE_HPP

#include <tuple>
#include <type_traits>

#if !( ( __cpp_structured_bindings >= 202400L ) && ( __cplusplus >= 202400L ) )
#include <cstddef>
#include <utility>
#endif

namespace tao::pq::internal
{

   template< typename... Ts >
   struct aggregate_members
   {};

   // decltype of an unparenthesized binding preserves reference members.
   // std::tie alone would make every member look like a reference.
   template< typename... Ts >
   using aggregate_types = aggregate_members< std::remove_cv_t< Ts >... >;

   // sizeof rejects bit-fields without invoking an overloaded operator&.
   // Incomplete types can also fail this check, but cannot be bit-fields.
   template< typename T, bool HasSize >
   using aggregate_parameter = std::conditional_t< HasSize || !std::is_scalar_v< T >, T&, std::remove_cv_t< T > >;

   // Explicit Ts preserve ordinary references and copy bit-fields before
   // the tuple's forwarding constructor can try to bind references to them.
   template< typename... Ts >
   constexpr auto make_aggregate_tuple( Ts... values ) noexcept -> std::tuple< Ts... >
   {
      return std::tuple< Ts... >( values... );
   }

   // clang-format off

#define TAO_PQ_CAPTURE_TYPE( X ) aggregate_parameter< decltype( X ), requires { sizeof( X ); } >

#if ( __cpp_structured_bindings >= 202400L ) && ( __cplusplus >= 202400L )

   template< bool Types, typename T >
      requires( std::is_aggregate_v< T > && !std::is_empty_v< T > && !std::is_union_v< T > )
   constexpr auto decompose_aggregate( T& value ) noexcept
   {
      auto& [ ...values ] = value;
      if constexpr( Types ) {
         return aggregate_types< decltype( values )... >{};
      }
      else {
         return internal::make_aggregate_tuple< TAO_PQ_CAPTURE_TYPE( values )... >( values... );
      }
   }

#else

   // clang-format on

   struct convert_to_any
   {
      // Model an existing object so probing a nested tuple of references
      // does not bind its elements to temporaries. Use a prvalue only
      // where initializing a value member requires guaranteed copy elision.
      template< typename T >
         requires std::is_move_constructible_v< T >
      operator T&&() const noexcept;

      template< typename T >
         requires( !std::is_move_constructible_v< T > )
      operator T() const noexcept;

      // Fall back to an lvalue for mutable reference members. Prefer the
      // less cv-qualified conversions above for value members.
      template< typename T >
      operator T&() const volatile noexcept;
   };

   template< std::size_t >
   using indexed_convert_to_any = convert_to_any;

   template< typename T, std::size_t N >
   concept check_aggregate_args = []< std::size_t... Is >( std::index_sequence< Is... > ) {
      return requires { T{ indexed_convert_to_any< Is >{}... }; };
   }( std::make_index_sequence< N >() );

   template< typename T, std::size_t N = 1 >
   consteval auto count_aggregate_args() -> std::size_t
   {
      if constexpr( N > 99 ) {
         return 0;
      }
      else if constexpr( check_aggregate_args< T, N > && !check_aggregate_args< T, N + 1 > ) {
         return N;
      }
      else {
         return count_aggregate_args< T, N + 1 >();
      }
   }

   // clang-format off

// Generate the same list of bindings for names and for their declared types.
// Each prefix contributes ten names and the last group contributes 1 to 10.
#define TAO_PQ_NAME( X ) X
#define TAO_PQ_1( F, P ) F( P##0 )
#define TAO_PQ_2( F, P ) TAO_PQ_1( F, P ), F( P##1 )
#define TAO_PQ_3( F, P ) TAO_PQ_2( F, P ), F( P##2 )
#define TAO_PQ_4( F, P ) TAO_PQ_3( F, P ), F( P##3 )
#define TAO_PQ_5( F, P ) TAO_PQ_4( F, P ), F( P##4 )
#define TAO_PQ_6( F, P ) TAO_PQ_5( F, P ), F( P##5 )
#define TAO_PQ_7( F, P ) TAO_PQ_6( F, P ), F( P##6 )
#define TAO_PQ_8( F, P ) TAO_PQ_7( F, P ), F( P##7 )
#define TAO_PQ_9( F, P ) TAO_PQ_8( F, P ), F( P##8 )
#define TAO_PQ_10( F, P ) TAO_PQ_9( F, P ), F( P##9 )

#define TAO_PQ_PREFIX_0( F )
#define TAO_PQ_PREFIX_1( F ) TAO_PQ_PREFIX_0( F ) TAO_PQ_10( F, a ),
#define TAO_PQ_PREFIX_2( F ) TAO_PQ_PREFIX_1( F ) TAO_PQ_10( F, b ),
#define TAO_PQ_PREFIX_3( F ) TAO_PQ_PREFIX_2( F ) TAO_PQ_10( F, c ),
#define TAO_PQ_PREFIX_4( F ) TAO_PQ_PREFIX_3( F ) TAO_PQ_10( F, d ),
#define TAO_PQ_PREFIX_5( F ) TAO_PQ_PREFIX_4( F ) TAO_PQ_10( F, e ),
#define TAO_PQ_PREFIX_6( F ) TAO_PQ_PREFIX_5( F ) TAO_PQ_10( F, f ),
#define TAO_PQ_PREFIX_7( F ) TAO_PQ_PREFIX_6( F ) TAO_PQ_10( F, g ),
#define TAO_PQ_PREFIX_8( F ) TAO_PQ_PREFIX_7( F ) TAO_PQ_10( F, h ),
#define TAO_PQ_PREFIX_9( F ) TAO_PQ_PREFIX_8( F ) TAO_PQ_10( F, i ),

#define TAO_PQ_MEMBERS( F, T, U ) TAO_PQ_PREFIX_##T( F ) TAO_PQ_##U( F, x )
#define TAO_PQ_TIE( T, U )                                                          \
   if constexpr( cnt == 10 * T + U ) {                                              \
      auto& [ TAO_PQ_MEMBERS( TAO_PQ_NAME, T, U ) ] = value;                        \
      if constexpr( Types ) {                                                       \
         return aggregate_types< TAO_PQ_MEMBERS( decltype, T, U ) >{};              \
      }                                                                             \
      else {                                                                        \
         return internal::make_aggregate_tuple<                                     \
            TAO_PQ_MEMBERS( TAO_PQ_CAPTURE_TYPE, T, U )                             \
         >( TAO_PQ_MEMBERS( TAO_PQ_NAME, T, U ) );                                  \
      }                                                                             \
   }

#define TAO_PQ_TIE10( T )                                                  \
   TAO_PQ_TIE( T, 1 )                                                      \
   TAO_PQ_TIE( T, 2 )                                                      \
   TAO_PQ_TIE( T, 3 )                                                      \
   TAO_PQ_TIE( T, 4 )                                                      \
   TAO_PQ_TIE( T, 5 )                                                      \
   TAO_PQ_TIE( T, 6 )                                                      \
   TAO_PQ_TIE( T, 7 )                                                      \
   TAO_PQ_TIE( T, 8 )                                                      \
   TAO_PQ_TIE( T, 9 )                                                      \
   TAO_PQ_TIE( T, 10 )

   template< bool Types, typename T >
      requires( std::is_aggregate_v< T > && !std::is_empty_v< T > && !std::is_union_v< T > )
   constexpr auto decompose_aggregate( T& value ) noexcept
   {
      constexpr auto cnt = count_aggregate_args< std::remove_cv_t< T > >();
      TAO_PQ_TIE10( 0 )
      TAO_PQ_TIE10( 1 )
      TAO_PQ_TIE10( 2 )
      TAO_PQ_TIE10( 3 )
      TAO_PQ_TIE10( 4 )
      TAO_PQ_TIE10( 5 )
      TAO_PQ_TIE10( 6 )
      TAO_PQ_TIE10( 7 )
      TAO_PQ_TIE10( 8 )
      TAO_PQ_TIE10( 9 )
   }

#undef TAO_PQ_TIE10
#undef TAO_PQ_TIE
#undef TAO_PQ_MEMBERS
#undef TAO_PQ_PREFIX_9
#undef TAO_PQ_PREFIX_8
#undef TAO_PQ_PREFIX_7
#undef TAO_PQ_PREFIX_6
#undef TAO_PQ_PREFIX_5
#undef TAO_PQ_PREFIX_4
#undef TAO_PQ_PREFIX_3
#undef TAO_PQ_PREFIX_2
#undef TAO_PQ_PREFIX_1
#undef TAO_PQ_PREFIX_0
#undef TAO_PQ_10
#undef TAO_PQ_9
#undef TAO_PQ_8
#undef TAO_PQ_7
#undef TAO_PQ_6
#undef TAO_PQ_5
#undef TAO_PQ_4
#undef TAO_PQ_3
#undef TAO_PQ_2
#undef TAO_PQ_1
#undef TAO_PQ_NAME

#endif

#undef TAO_PQ_CAPTURE_TYPE

   // clang-format on

   template< typename T >
   constexpr auto tie_aggregate( const T& value ) noexcept
   {
      return decompose_aggregate< false >( value );
   }

}  // namespace tao::pq::internal

#endif
