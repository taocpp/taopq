// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_TRAITS_HPP
#define TAO_PQ_RESULT_TRAITS_HPP

#include <concepts>
#include <cstddef>
#include <deque>
#include <initializer_list>
#include <limits>
#include <list>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <tao/pq/binary.hpp>
#include <tao/pq/bind.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/conversion.hpp>
#include <tao/pq/internal/exclusive_scan.hpp>
#include <tao/pq/internal/from_chars.hpp>
#include <tao/pq/oid.hpp>

namespace tao::pq
{
   template< typename >
   struct result_traits;

   template< typename >
   inline constexpr std::size_t result_traits_size = 1;

   template< typename T >
      requires requires { result_traits< T >::size; }
   inline constexpr std::size_t result_traits_size< T > = result_traits< T >::size;

   template< typename T >
   inline constexpr bool result_traits_self_contained = false;

   template< typename T >
      requires requires { result_traits< T >::self_contained; }
   inline constexpr bool result_traits_self_contained< T > = result_traits< T >::self_contained;

   class row;

   namespace internal
   {
      // Borrow the query row through nested conversions so only string and
      // string_view need to look up the field length. COPY has no such row.
      struct result_input
      {
         const char* data;
         const row* source = nullptr;
         std::size_t column = 0;

         [[nodiscard]] auto view() const noexcept -> std::string_view;
      };

      template< typename T >
      struct builtin_result;

      // Inheritance opts direct conversions into deferred diagnostics. Wrappers
      // can also inherit builtin_result when they only support row conversion.
      template< typename T >
      concept uses_builtin_result = std::is_base_of_v< builtin_result< T >, result_traits< T > >;

      struct result_parser
      {
         // Only built-in parsers defer reporting failures until the field is known.
         template< typename T >
         [[nodiscard]] static constexpr auto convert( result_input input ) -> T
         {
            if constexpr( std::same_as< T, std::string_view > || std::same_as< T, std::string > ) {
               return T( input.view() );
            }
            else if constexpr( uses_builtin_result< T > ) {
               if constexpr( requires { result_traits< T >::parse( input ); } ) {
                  return result_traits< T >::parse( input );
               }
               else {
                  return result_traits< T >::parse( input.data );
               }
            }
            else {
               // Pass a pointer lvalue so overload resolution matches result_type_direct.
               return result_traits< T >::from( input.data );
            }
         }
      };

      // Calling from() directly, including from user code, ends the conversion.
      // Nested built-in conversions use result_parser so array and field context
      // can be added before constructing the public exception.
      template< typename T >
      struct builtin_result
      {
         [[nodiscard]] static constexpr auto from( const char* value ) -> T
         {
            try {
               return result_parser::convert< T >( { value } );
            }
            catch( conversion_failure& e ) {
               e.raise();
            }
         }
      };

      // Check supplied members before instantiating the variable templates, then
      // check the effective values in case the caller specialized them directly.
      // clang-format off
      template< typename T >
      concept valid_result_metadata =
         ( !requires { result_traits< T >::size; } || requires {
            requires std::same_as< decltype( result_traits< T >::size ), const std::size_t >;
            typename std::integral_constant< std::size_t, result_traits< T >::size >;
         } ) &&
         ( !requires { result_traits< T >::self_contained; } || requires {
            requires std::same_as< decltype( result_traits< T >::self_contained ), const bool >;
            typename std::bool_constant< result_traits< T >::self_contained >;
         } ) &&
         requires {
            requires std::same_as< decltype( result_traits_size< T > ), const std::size_t >;
            typename std::integral_constant< std::size_t, result_traits_size< T > >;
            requires std::same_as< decltype( result_traits_self_contained< T > ), const bool >;
            typename std::bool_constant< result_traits_self_contained< T > >;
         };
      // clang-format on

      template< typename T >
      concept has_direct_from = ( result_traits_size< T > == 1 ) && requires( const char* s ) {
         { result_traits< T >::from( s ) } -> std::same_as< T >;
      };

      template< typename T >
      concept valid_result_null = !requires { result_traits< T >::null(); } || requires {
         { result_traits< T >::null() } -> std::same_as< T >;
      };

   }  // namespace internal

   template< typename T >
   concept result_type_direct = internal::valid_result_metadata< T > && internal::has_direct_from< T > && internal::valid_result_null< T >;

   class table_row;

   // An invalid null() must not redirect a direct conversion to the row overload.
   template< typename T >
   concept result_type_composite = internal::valid_result_metadata< T > && ( result_traits_size< T > > 0 ) && !internal::has_direct_from< T > && requires( const row& r ) {
      { result_traits< T >::from( r ) } -> std::same_as< T >;
   };

   template< typename T >
   concept result_type = result_type_direct< T > || result_type_composite< T >;

   template< typename T >
   concept self_contained_result_type = result_type< T > && result_traits_self_contained< T >;

   template<>
   struct result_traits< const char* >
   {
      static constexpr bool self_contained = false;

      [[nodiscard]] static auto from( const char* value )
      {
         return value;
      }
   };

   template<>
   struct result_traits< std::string_view >
   {
      static constexpr bool self_contained = false;

      [[nodiscard]] static auto from( const char* value ) -> std::string_view
      {
         return value;
      }
   };

   template<>
   struct result_traits< bool >
      : internal::builtin_result< bool >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;
      [[nodiscard]] static auto parse( const char* value ) -> bool;
   };

   template<>
   struct result_traits< char >
      : internal::builtin_result< char >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;
      [[nodiscard]] static auto parse( const char* value ) -> char;
   };

   // Explicit specializations prevent applications from replacing these scalar conversions.
   template<>
   struct result_traits< signed char >
      : internal::builtin_result< signed char >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> signed char
      {
         return internal::from_chars< signed char >( value );
      }
   };

   template<>
   struct result_traits< unsigned char >
      : internal::builtin_result< unsigned char >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> unsigned char
      {
         return internal::from_chars< unsigned char >( value );
      }
   };

   template<>
   struct result_traits< short >
      : internal::builtin_result< short >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> short
      {
         return internal::from_chars< short >( value );
      }
   };

   template<>
   struct result_traits< unsigned short >
      : internal::builtin_result< unsigned short >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> unsigned short
      {
         return internal::from_chars< unsigned short >( value );
      }
   };

   template<>
   struct result_traits< int >
      : internal::builtin_result< int >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> int
      {
         return internal::from_chars< int >( value );
      }
   };

   template<>
   struct result_traits< unsigned int >
      : internal::builtin_result< unsigned int >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> unsigned int
      {
         return internal::from_chars< unsigned int >( value );
      }
   };

   template<>
   struct result_traits< long >
      : internal::builtin_result< long >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> long
      {
         return internal::from_chars< long >( value );
      }
   };

   template<>
   struct result_traits< unsigned long >
      : internal::builtin_result< unsigned long >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> unsigned long
      {
         return internal::from_chars< unsigned long >( value );
      }
   };

   template<>
   struct result_traits< long long >
      : internal::builtin_result< long long >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> long long
      {
         return internal::from_chars< long long >( value );
      }
   };

   template<>
   struct result_traits< unsigned long long >
      : internal::builtin_result< unsigned long long >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> unsigned long long
      {
         return internal::from_chars< unsigned long long >( value );
      }
   };

   template<>
   struct result_traits< oid >
      : internal::builtin_result< oid >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;

      [[nodiscard]] static constexpr auto parse( const char* value ) -> oid
      {
         return static_cast< oid >( internal::from_chars< Oid, oid >( value ) );
      }
   };

   template<>
   struct result_traits< float >
      : internal::builtin_result< float >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;
      [[nodiscard]] static auto parse( const char* value ) -> float;
   };

   template<>
   struct result_traits< double >
      : internal::builtin_result< double >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;
      [[nodiscard]] static auto parse( const char* value ) -> double;
   };

   template<>
   struct result_traits< long double >
      : internal::builtin_result< long double >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;
      [[nodiscard]] static auto parse( const char* value ) -> long double;
   };

   template<>
   struct result_traits< std::string >
   {
      static constexpr bool self_contained = true;

      [[nodiscard]] static auto from( const char* value ) -> std::string
      {
         return value;
      }
   };

   template<>
   struct result_traits< binary >
      : internal::builtin_result< binary >
   {
      static constexpr bool self_contained = true;

   private:
      friend struct internal::result_parser;
      [[nodiscard]] static auto parse( const char* value ) -> binary;
   };

   namespace internal
   {
      // Row overloads must not also match a const char* when probing direct conversions.
      template< typename T >
      concept result_row = std::same_as< T, row > || std::same_as< T, table_row >;

      // Direct conversions are shared. A row conversion may only support ordinary results.
      // clang-format off
      template< typename T, typename Row >
      concept result_type_for = result_type_direct< T > ||
                                ( result_type_composite< T > && requires( const Row& r ) {
                                   { result_traits< T >::from( r ) } -> std::same_as< T >;
                                } );
      // clang-format on

      // A custom array element conversion can reassign the caller's row view.
      // Keep the original coordinates for any later failure in the same field.
      template< result_type_direct T, result_row Row >
      [[nodiscard]] auto convert_field( const Row source, const std::size_t column ) -> T
      {
         try {
            const char* value;
            if constexpr( requires { result_traits< T >::null(); } ) {
               value = source.get_nullable( column );
               if( !value ) {
                  return result_traits< T >::null();
               }
            }
            else {
               value = source.get( column );
            }
            if constexpr( std::same_as< Row, row > ) {
               return result_parser::convert< T >( { value, &source, column } );
            }
            else {
               return result_parser::convert< T >( { value } );
            }
         }
         catch( conversion_failure& e ) {
            e.diagnostics.column = source.m_offset + column;
            if constexpr( std::same_as< Row, row > ) {
               e.diagnostics.row = source.m_row;
               e.diagnostics.column_name = source.name( column );
            }
            e.raise();
         }
      }

      template< result_type_composite T, result_row Row >
         requires result_type_for< T, Row >
      [[nodiscard]] auto convert_composite( const Row& source, const std::size_t column ) -> T
      {
         // Pass a const lvalue so overload resolution matches result_type_for.
         const auto input = source.slice( column, result_traits_size< T > );
         return result_traits< T >::from( input );
      }

      // These standard containers with std::allocator construct an element from
      // the converted value passed by rvalue reference. A custom container can
      // consume the prvalue directly, and a custom allocator can construct it differently.
      template< typename >
      inline constexpr bool requires_element_transfer = false;

      template< typename T >
      inline constexpr bool requires_element_transfer< std::vector< T > > = true;

      template< typename T >
      inline constexpr bool requires_element_transfer< std::deque< T > > = true;

      template< typename T >
      inline constexpr bool requires_element_transfer< std::list< T > > = true;

      template< typename T, typename Compare >
      inline constexpr bool requires_element_transfer< std::set< T, Compare > > = true;

      template< typename T, typename Compare >
      inline constexpr bool requires_element_transfer< std::multiset< T, Compare > > = true;

      template< typename T, typename Hash, typename Equal >
      inline constexpr bool requires_element_transfer< std::unordered_set< T, Hash, Equal > > = true;

      template< typename T, typename Hash, typename Equal >
      inline constexpr bool requires_element_transfer< std::unordered_multiset< T, Hash, Equal > > = true;

      template< typename Key, typename T, typename Compare >
      inline constexpr bool requires_element_transfer< std::map< Key, T, Compare > > = true;

      template< typename Key, typename T, typename Compare >
      inline constexpr bool requires_element_transfer< std::multimap< Key, T, Compare > > = true;

      template< typename Key, typename T, typename Hash, typename Equal >
      inline constexpr bool requires_element_transfer< std::unordered_map< Key, T, Hash, Equal > > = true;

      template< typename Key, typename T, typename Hash, typename Equal >
      inline constexpr bool requires_element_transfer< std::unordered_multimap< Key, T, Hash, Equal > > = true;

      template< typename C >
      concept transferable_result_element = !requires_element_transfer< C > || std::is_constructible_v< typename C::value_type, typename C::value_type&& >;

      // Positional insertion into a vector or deque requires assignable elements
      // even at end(). Preserve hinted insertion for custom containers.
      template< typename >
      inline constexpr bool collect_with_push_back = false;

      template< typename T, typename Allocator >
      inline constexpr bool collect_with_push_back< std::vector< T, Allocator > > = true;

      template< typename T, typename Allocator >
      inline constexpr bool collect_with_push_back< std::deque< T, Allocator > > = true;

      // Check the shortcut arguments before looking up the container's value_type.
      // Instantiating an invalid standard container can cause a hard error.
      template< typename T >
      concept container_object = std::is_object_v< T > && requires { sizeof( T ); } && !std::is_abstract_v< T >;

      template< typename T >
      concept vector_element = container_object< T > && std::same_as< T, std::remove_cv_t< T > >;

      // A custom conversion for the entire map entry can supply a reference.
      template< typename T >
      concept mapped_element = std::is_reference_v< T > || container_object< T >;

      // clang-format off
      template< typename C, typename Row >
      concept result_container = result_type_for< typename C::value_type, Row > &&
                                 ( !std::same_as< Row, table_row > || result_traits_self_contained< typename C::value_type > ) &&
                                 transferable_result_element< C > &&
                                 std::default_initializable< C > && std::move_constructible< C > &&
                                 ( ( collect_with_push_back< C > && requires( C& c, const Row& r ) {
                                        c.push_back( r.template get< typename C::value_type >( 0 ) );
                                     } ) ||
                                   ( !collect_with_push_back< C > && requires( C& c, const Row& r ) {
                                        c.insert( c.end(), r.template get< typename C::value_type >( 0 ) );
                                     } ) );
      // clang-format on

      template< result_row Row, result_container< Row > C >
      void collect_row( C& container, const Row& source )
      {
         // The caller checks the column count once, even for an empty result.
         using value_type = typename C::value_type;
         if constexpr( collect_with_push_back< C > ) {
            container.push_back( source.template get< value_type >( 0 ) );
         }
         else {
            container.insert( container.end(), source.template get< value_type >( 0 ) );
         }
      }

      // Converted elements are temporaries. Only strip top-level cv-qualifiers
      // (e.g. a map's const key), never a reference to the temporary.
      template< typename T >
      concept result_element = !std::is_reference_v< T > && result_type< std::remove_cv_t< T > >;

      // Unlike aggregate initialization, wrapper constructors must transfer the converted value.
      template< typename T >
      concept storable_result_element = result_element< T > && std::is_constructible_v< T, std::remove_cv_t< T > >;

      template< typename T, typename R >
      concept result_argument = !std::same_as< std::decay_t< T >, R > && result_type< std::decay_t< T > > && ( !std::is_reference_v< T > || std::is_convertible_v< std::decay_t< T >, T > );

      // Valid components have positive widths. Zero rejects an empty or overflowing
      // composition before computing any column offsets.
      [[nodiscard]] consteval auto checked_result_size( const std::initializer_list< std::size_t > widths ) noexcept -> std::size_t
      {
         std::size_t total = 0;
         for( const auto width : widths ) {
            if( width > std::numeric_limits< std::size_t >::max() - total ) {
               return 0;
            }
            total += width;
         }
         return total;
      }

      template< typename... Ts >
      inline constexpr std::size_t composite_result_size = checked_result_size( { result_traits_size< std::remove_cv_t< Ts > >... } );

      template< typename, typename, typename >
      struct from_taopq
      {};

      // Only inspect the class providing from_taopq(). An application type
      // can have an unrelated member named self_contained.
      template< typename T, typename R >
      concept has_intrusive_ownership = std::same_as< T, R > && requires { T::taopq_self_contained; };

      template< typename T, typename R >
      concept has_binding_ownership = !std::same_as< T, R > && requires { T::self_contained; };

      // clang-format off
      template< typename T, typename R >
      concept valid_conversion_ownership =
         ( !has_intrusive_ownership< T, R > || requires {
            requires std::same_as< decltype( T::taopq_self_contained ), const bool >;
            typename std::bool_constant< T::taopq_self_contained >;
         } ) &&
         ( !has_binding_ownership< T, R > || requires {
            requires std::same_as< decltype( T::self_contained ), const bool >;
            typename std::bool_constant< T::self_contained >;
         } );
      // clang-format on

      template< typename T, typename R, result_argument< R >... As >
         requires( composite_result_size< std::decay_t< As >... > > 0 ) && valid_conversion_ownership< T, R >
      struct from_taopq< T, R, R( As... ) >
         : builtin_result< R >
      {
      private:
         static constexpr bool direct = sizeof...( As ) == 1 && ( result_type_direct< std::decay_t< As > > && ... );

         friend struct result_parser;

         [[nodiscard]] static auto parse( const result_input input ) -> R
            requires direct
         {
            return T::from_taopq( result_parser::convert< std::decay_t< As > >( input )... );
         }

      public:
         static constexpr std::size_t size = composite_result_size< std::decay_t< As >... >;
         static constexpr bool self_contained = [] {
            if constexpr( has_intrusive_ownership< T, R > ) {
               return T::taopq_self_contained;
            }
            else if constexpr( has_binding_ownership< T, R > ) {
               return T::self_contained;
            }
            else {
               return ( result_traits_self_contained< std::decay_t< As > > && ... );
            }
         }();

         [[nodiscard]] static auto null() -> R
            requires( direct && requires { T::from_taopq( result_traits< std::decay_t< As > >::null()... ); } )
         {
            return T::from_taopq( result_traits< std::decay_t< As > >::null()... );
         }

         [[nodiscard]] static auto from( const char* value ) -> R
            requires direct
         {
            return builtin_result< R >::from( value );
         }

      private:
         template< typename Row, std::size_t... Ns >
         [[nodiscard]] static auto from_impl( const Row& row, std::index_sequence< Ns... > /*unused*/ ) -> R
         {
            return T::from_taopq( row.template get< std::decay_t< As > >( Ns )... );
         }

      public:
         template< result_row Row >
            requires( result_type_for< std::decay_t< As >, Row > && ... )
         [[nodiscard]] static auto from( const Row& row ) -> R
         {
            return from_taopq::from_impl( row, exclusive_scan_t< std::index_sequence< result_traits_size< std::decay_t< As > >... > >() );
         }
      };

      template< typename T, typename R, typename... As >
      struct from_taopq< T, R, R( As... ) noexcept >
         : from_taopq< T, R, R( As... ) >
      {};

   }  // namespace internal

   template< typename T >
      requires requires { T::from_taopq; }
   struct result_traits< T >
      : internal::from_taopq< T, T, decltype( T::from_taopq ) >
   {};

   template< typename T >
      requires requires { bind< T >::from_taopq; }
   struct result_traits< T >
      : internal::from_taopq< bind< T >, T, decltype( bind< T >::from_taopq ) >
   {};

}  // namespace tao::pq

#endif
