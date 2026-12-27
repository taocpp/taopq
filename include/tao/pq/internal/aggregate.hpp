// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_AGGREGATE_HPP
#define TAO_PQ_INTERNAL_AGGREGATE_HPP

#include <tuple>
#include <type_traits>

#if !( ( __cpp_structured_bindings >= 202411L ) && ( __cplusplus >= 202400L ) )
#include <cstddef>
#include <utility>
#endif

namespace tao::pq::internal
{

   // sizeof rejects bit-fields without invoking an overloaded operator&.
   // Incomplete types can also fail this check, but cannot be bit-fields.
   template< typename T, bool has_size >
   struct aggregate_member
   {
      static constexpr bool bit_field = !has_size && std::is_scalar_v< T >;
      using type = std::remove_cv_t< T >;
      using parameter = std::conditional_t< bit_field, type, T& >;
   };

   template< bool has_bit_fields, typename... Ts >
   struct aggregate_members
   {};

   // decltype of an unparenthesized binding preserves reference members.
   // Keep the bit-field flag because the declared type loses the field width.
   template< typename... members >
   using aggregate_types = aggregate_members< ( members::bit_field || ... ), typename members::type... >;

   // Explicit Ts preserve ordinary references and copy bit-fields before
   // the tuple's forwarding constructor can try to bind references to them.
   template< typename... Ts >
   constexpr auto make_aggregate_tuple( Ts... values ) noexcept -> std::tuple< Ts... >
   {
      return std::tuple< Ts... >( values... );
   }

   // clang-format off

#define TAO_PQ_MEMBER_TYPE( X ) aggregate_member< decltype( X ), requires { sizeof( X ); } >
#define TAO_PQ_CAPTURE_TYPE( X ) typename TAO_PQ_MEMBER_TYPE( X )::parameter

#if ( __cpp_structured_bindings >= 202411L ) && ( __cplusplus >= 202400L )

   template< bool types, typename T >
      requires( std::is_aggregate_v< T > && !std::is_empty_v< T > && !std::is_union_v< T > )
   constexpr auto decompose_aggregate( T& value ) noexcept
   {
      auto& [ ...values ] = value;
      if constexpr( types ) {
         return aggregate_types< TAO_PQ_MEMBER_TYPE( values )... >{};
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

   template< typename T, std::size_t N >
   concept direct_aggregate_args = []< std::size_t... Is >( std::index_sequence< Is... > ) {
      return requires { T( indexed_convert_to_any< Is >{}... ); };
   }( std::make_index_sequence< N >() );

   // Brace elision lets a built-in array consume multiple initializers.
   // Replace one initializer with {} to consume the whole member. The
   // number of remaining initializers tells us where the next member starts.
   template< typename T, std::size_t before, std::size_t after >
   concept check_aggregate_member = []< std::size_t... L, std::size_t... R >( std::index_sequence< L... >, std::index_sequence< R... > ) {
      return requires { T{ indexed_convert_to_any< L >{}..., {}, indexed_convert_to_any< R >{}... }; };
   }( std::make_index_sequence< before >(), std::make_index_sequence< after >() );

   // A required trailing member can make only one length valid. Search
   // in order, splitting the range to keep template depth logarithmic.
   template< std::size_t first_index, std::size_t last_index, typename predicate >
   consteval auto first_aggregate_match( predicate test ) -> std::size_t
   {
      if constexpr( first_index == last_index ) {
         return test.template operator()< first_index >() ? first_index : 0;
      }
      else {
         constexpr auto mid = first_index + ( last_index - first_index ) / 2;
         constexpr auto found = first_aggregate_match< first_index, mid >( test );
         if constexpr( found != 0 ) {
            return found;
         }
         else {
            return first_aggregate_match< mid + 1, last_index >( test );
         }
      }
   }

   template< typename T, std::size_t end, std::size_t I = 0, std::size_t count = 0 >
   consteval auto count_aggregate_members() -> std::size_t
   {
      if constexpr( I == end ) {
         return count;
      }
      else if constexpr( count == 99 ) {
         return 0;
      }
      else {
         constexpr auto next = first_aggregate_match< I + 1, end >( []< std::size_t J > { return check_aggregate_member< T, I, end - J >; } );
         // A reference or another member that cannot accept {} takes one slot.
         return count_aggregate_members< T, end, next ? next : I + 1, count + 1 >();
      }
   }

   // Parenthesized aggregate initialization does not elide braces. A single
   // explicit {} can therefore skip even a very large array between references.
   template< typename T, std::size_t before, std::size_t after >
   concept complete_aggregate = []< std::size_t... L, std::size_t... R >( std::index_sequence< L... >, std::index_sequence< R... > ) {
      constexpr bool fits = requires { T( indexed_convert_to_any< L >{}..., {}, indexed_convert_to_any< R >{}... ); };
      constexpr bool more = requires { T( indexed_convert_to_any< L >{}..., {}, indexed_convert_to_any< R >{}..., {} ); };
      constexpr bool more_with_value = requires { T( indexed_convert_to_any< L >{}..., {}, indexed_convert_to_any< R >{}..., convert_to_any{} ); };
      return fits && !more && !more_with_value;
   }( std::make_index_sequence< before >(), std::make_index_sequence< after >() );

   // Try one position per flat probe to avoid a quadratic search. Visit
   // (before, after) in order (0,1), (1,0), (0,2), (1,1), (2,0), ...
   // Skip (0,0) because T({}) can also invoke the copy constructor.
   consteval auto aggregate_position( std::size_t n ) -> std::pair< std::size_t, std::size_t >
   {
      std::size_t size = 2;
      while( n > size ) {
         n -= size++;
      }
      return { n - 1, size - n };
   }

   template< typename T, std::size_t N >
   inline constexpr std::size_t direct_aggregate_size = [] {
      constexpr auto p = aggregate_position( N );
      if constexpr( p.first + p.second < 99 && complete_aggregate< T, p.first, p.second > ) {
         return p.first + 1 + p.second;
      }
      return std::size_t( 0 );
   }();

   template< typename T >
   consteval auto count_aggregate_args() -> std::size_t
   {
      // Allow one slot per byte of array storage plus up to 99 other
      // members, including bit-fields and overlapping empty members.
      constexpr auto n = first_aggregate_match< 1, sizeof( T ) + 99 >( []< std::size_t N > {
         return direct_aggregate_size< T, N > != 0 || ( check_aggregate_args< T, N > && !check_aggregate_args< T, N + 1 > );
      } );
      if constexpr( n == 0 ) {
         return 0;
      }
      else if constexpr( direct_aggregate_size< T, n > != 0 ) {
         return direct_aggregate_size< T, n >;
      }
      else if constexpr( direct_aggregate_args< T, n > ) {
         // The same count works without brace elision. Avoid scanning every reference.
         return n <= 99 ? n : 0;
      }
      else {
         return count_aggregate_members< T, n >();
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
      if constexpr( types ) {                                                       \
         return aggregate_types< TAO_PQ_MEMBERS( TAO_PQ_MEMBER_TYPE, T, U ) >{};    \
      }                                                                             \
      else {                                                                        \
         return internal::make_aggregate_tuple<                                     \
            TAO_PQ_MEMBERS( TAO_PQ_CAPTURE_TYPE, T, U )                             \
         >( TAO_PQ_MEMBERS( TAO_PQ_NAME, T, U ) );                                  \
      }                                                                             \
   }

#define TAO_PQ_GROUP( F, T )                             \
   F( T, 1 ) F( T, 2 ) F( T, 3 ) F( T, 4 ) F( T, 5 ) \
   F( T, 6 ) F( T, 7 ) F( T, 8 ) F( T, 9 )

#define TAO_PQ_EACH_ARITY( F ) \
   TAO_PQ_GROUP( F, 0 ) F( 0, 10 ) \
   TAO_PQ_GROUP( F, 1 ) F( 1, 10 ) \
   TAO_PQ_GROUP( F, 2 ) F( 2, 10 ) \
   TAO_PQ_GROUP( F, 3 ) F( 3, 10 ) \
   TAO_PQ_GROUP( F, 4 ) F( 4, 10 ) \
   TAO_PQ_GROUP( F, 5 ) F( 5, 10 ) \
   TAO_PQ_GROUP( F, 6 ) F( 6, 10 ) \
   TAO_PQ_GROUP( F, 7 ) F( 7, 10 ) \
   TAO_PQ_GROUP( F, 8 ) F( 8, 10 ) \
   TAO_PQ_GROUP( F, 9 )

// Each {} initializes one direct member regardless of array extent. A
// following member with a default initializer might still require a value.
#define TAO_PQ_EMPTY( X ) {}
#define TAO_PQ_COUNT( A, B )                                                                    \
   if constexpr( requires { T{ TAO_PQ_MEMBERS( TAO_PQ_EMPTY, A, B ) }; } &&                     \
                 !requires { T{ TAO_PQ_MEMBERS( TAO_PQ_EMPTY, A, B ), {} }; } &&               \
                 !requires { T{ TAO_PQ_MEMBERS( TAO_PQ_EMPTY, A, B ), convert_to_any{} }; } ) { \
      return 10 * A + B;                                                                       \
   }                                                                                           \
   else

   template< typename T >
   consteval auto aggregate_size() -> std::size_t
   {
      if constexpr( requires { T{}; } ) {
         TAO_PQ_EACH_ARITY( TAO_PQ_COUNT )
         if constexpr( requires { T{ TAO_PQ_MEMBERS( TAO_PQ_EMPTY, 9, 10 ) }; } ) {
            return 0;
         }
         else {
            return count_aggregate_args< T >();
         }
      }
      else {
         return count_aggregate_args< T >();
      }
   }

#undef TAO_PQ_COUNT
#undef TAO_PQ_EMPTY

   template< bool types, typename T >
      requires( std::is_aggregate_v< T > && !std::is_empty_v< T > && !std::is_union_v< T > )
   constexpr auto decompose_aggregate( T& value ) noexcept
   {
      constexpr auto cnt = aggregate_size< std::remove_cv_t< T > >();
      TAO_PQ_EACH_ARITY( TAO_PQ_TIE )
      if constexpr( cnt == 0 ) {
         // Neither parameter nor result conversion accepts an empty tuple here.
         return std::tuple<>();
      }
   }

#undef TAO_PQ_EACH_ARITY
#undef TAO_PQ_GROUP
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
#undef TAO_PQ_MEMBER_TYPE

   // clang-format on

   template< typename T >
   constexpr auto tie_aggregate( const T& value ) noexcept
   {
      return decompose_aggregate< false >( value );
   }

}  // namespace tao::pq::internal

#endif
