// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result_traits.hpp>

// Verify the native specialization before including the umbrella header.
static_assert( tao::pq::result_type_direct< tao::pq::oid > );
static_assert( tao::pq::result_traits< tao::pq::oid >::self_contained );
static_assert( tao::pq::result_traits< tao::pq::oid >::from( "0" ) == tao::pq::oid::invalid );
static_assert( tao::pq::result_traits< tao::pq::oid >::from( "00023" ) == tao::pq::oid::int4 );
static_assert( tao::pq::result_traits< tao::pq::oid >::from( "4294967295" ) == static_cast< tao::pq::oid >( 4294967295U ) );

#include "utils/macros.hpp"

#include <array>
#include <compare>
#include <concepts>
#include <cstddef>
#include <deque>
#include <forward_list>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <tao/pq.hpp>
#include <tao/pq/internal/exclusive_scan.hpp>

using tao::pq::internal::exclusive_scan_t;

static_assert( std::same_as< exclusive_scan_t< std::index_sequence<> >, std::index_sequence<> > );
static_assert( std::same_as< exclusive_scan_t< std::index_sequence< 3 > >, std::index_sequence< 0 > > );
static_assert( std::same_as< exclusive_scan_t< std::index_sequence< 0, 2, 0, 1, 3, 0 > >, std::index_sequence< 0, 0, 2, 2, 3, 6 > > );
static_assert( std::same_as< exclusive_scan_t< std::integer_sequence< int, 3, -1, 2 > >, std::integer_sequence< int, 0, 3, 2 > > );

static_assert( !std::is_const_v< tao::pq::null_t > );
static_assert( std::same_as< decltype( tao::pq::null ), const tao::pq::null_t > );

static_assert( !tao::pq::result_type< void > );

static_assert( std::copyable< tao::pq::result > );
static_assert( std::movable< tao::pq::result > );
static_assert( std::is_nothrow_copy_constructible_v< tao::pq::result > );
static_assert( std::is_nothrow_move_constructible_v< tao::pq::result > );
static_assert( std::is_nothrow_copy_assignable_v< tao::pq::result > );
static_assert( std::is_nothrow_move_assignable_v< tao::pq::result > );
static_assert( std::is_nothrow_swappable_v< tao::pq::result > );
static_assert( std::copyable< std::optional< tao::pq::result > > );
static_assert( !std::is_assignable_v< tao::pq::result&&, const tao::pq::result& > );
static_assert( !std::is_assignable_v< tao::pq::result&&, tao::pq::result&& > );
static_assert( !std::default_initializable< tao::pq::result > );
static_assert( !std::equality_comparable< tao::pq::result > );

static_assert( requires( const tao::pq::field& f ) {
   { f.type() } -> std::same_as< tao::pq::oid >;
   { f.type_modifier() } -> std::same_as< int >;
   { f.table() } -> std::same_as< tao::pq::oid >;
   { f.table_column() } -> std::same_as< int >;
   { f.size() } -> std::same_as< std::size_t >;
   { f.view() } -> std::same_as< std::string_view >;
} );

static_assert( tao::pq::result_type< bool > );

static_assert( tao::pq::result_type< char > );
static_assert( tao::pq::result_type< signed char > );
static_assert( tao::pq::result_type< unsigned char > );
static_assert( !tao::pq::result_type< wchar_t > );
static_assert( !tao::pq::result_type< char8_t > );
static_assert( !tao::pq::result_type< char16_t > );
static_assert( !tao::pq::result_type< char32_t > );

static_assert( tao::pq::result_type< short > );
static_assert( tao::pq::result_type< unsigned short > );
static_assert( tao::pq::result_type< int > );
static_assert( tao::pq::result_type< unsigned > );
static_assert( tao::pq::result_type< long > );
static_assert( tao::pq::result_type< unsigned long > );
static_assert( tao::pq::result_type< long long > );
static_assert( tao::pq::result_type< unsigned long long > );

static_assert( tao::pq::result_type< float > );
static_assert( tao::pq::result_type< double > );
static_assert( tao::pq::result_type< long double > );

static_assert( tao::pq::result_type< const char* > );
static_assert( tao::pq::result_type< std::string > );
static_assert( tao::pq::result_type< std::string_view > );

static_assert( tao::pq::result_type< tao::pq::binary > );
static_assert( !tao::pq::result_type< tao::pq::binary_view > );

static_assert( !tao::pq::result_type< std::span< std::byte > > );
static_assert( !tao::pq::result_type< std::span< std::byte, 42 > > );
static_assert( !tao::pq::result_type< std::span< const std::byte > > );
static_assert( !tao::pq::result_type< std::span< const std::byte, 42 > > );
static_assert( tao::pq::result_type< std::vector< std::byte > > );

// optional
static_assert( tao::pq::result_type< std::optional< int > > );
static_assert( tao::pq::result_type< std::optional< std::string > > );

// pair
static_assert( tao::pq::result_type< std::pair< bool, int > > );
static_assert( tao::pq::result_type< std::pair< std::string, tao::pq::binary > > );

// tuple
template< typename T >
concept nullable_result = requires { tao::pq::result_traits< T >::null(); };

static_assert( !nullable_result< tao::pq::oid > );
static_assert( nullable_result< std::tuple< std::optional< int > > > );
static_assert( !nullable_result< std::tuple< int > > );
static_assert( !tao::pq::result_type< std::tuple<> > );
static_assert( tao::pq::result_type< std::tuple< int > > );
static_assert( tao::pq::result_type< std::tuple< bool, int, float > > );
static_assert( tao::pq::result_type< std::tuple< std::string, tao::pq::binary, unsigned > > );

// array
static_assert( !tao::pq::result_type< std::array< int, 42 > > );
static_assert( !tao::pq::result_type< std::array< std::string, 42 > > );
static_assert( !tao::pq::result_type< std::list< std::string_view > > );
static_assert( !tao::pq::result_type< std::vector< const char* > > );
static_assert( !tao::pq::result_type< std::vector< std::optional< std::string_view > > > );
static_assert( !tao::pq::result_type< std::vector< std::list< std::string_view > > > );
static_assert( tao::pq::result_type< std::set< double > > );
static_assert( tao::pq::result_type< std::unordered_set< char > > );
static_assert( !tao::pq::result_type< std::set< std::pair< int, double > > > );
static_assert( !tao::pq::result_type< std::set< std::tuple<> > > );
static_assert( tao::pq::result_type< std::set< std::tuple< int > > > );
static_assert( !tao::pq::result_type< std::set< std::tuple< bool, int, double > > > );

// note: vector<T> except for T == std::byte are registered as arrays by default
static_assert( tao::pq::result_type< std::vector< bool > > );
static_assert( tao::pq::result_type< std::vector< unsigned long long > > );

static_assert( tao::pq::result_type< std::vector< std::set< double > > > );
static_assert( tao::pq::result_type< std::set< std::vector< double > > > );

// aggregate
namespace example
{
   struct user
   {
      std::string name;
      int age;
      std::string planet;
   };

   struct user2
   {
      std::string name;
      int age;
      std::string planet;
   };

   struct user_view
   {
      std::optional< std::string_view > name;
      int age;
   };

   template< typename T >
   struct record
   {
      T value;
   };

   struct mixed
   {
      int id;
      const std::string& name;
      int age;
   };

   struct invalid_conversion
   {
      static auto from_taopq( int, const mixed& ) -> invalid_conversion;
   };

   struct no_arguments
   {
      static auto from_taopq() noexcept -> no_arguments;
   };

   struct mutable_argument
   {
      static auto from_taopq( int& ) -> mutable_argument;
   };

   struct invalid_binding
   {};

   struct wrong_return
   {
      static auto from_taopq( int ) -> int;
   };

   struct recursive_conversion
   {
      static auto from_taopq( const recursive_conversion& ) -> recursive_conversion;
   };

   struct both_conversions
   {};

   struct wrong_null
   {
      // Copy-initialization and direct-initialization from short select different constructors.
      wrong_null( int );
      explicit wrong_null( short );
   };

   struct wrapped_wrong_null
   {
      static auto from_taopq( wrong_null ) -> wrapped_wrong_null;
   };

   struct reference_null
   {};

   struct wrong_null_with_row
   {};

   struct lvalue_only
   {
      int value;
   };

   struct rvalue_only
   {};

   struct query_only
   {};

   struct query_argument
   {
      static auto from_taopq( int, const query_only& ) -> query_argument;
   };

   struct query_binding
   {};

   struct copy_only
   {};

   struct no_default
   {
      using value_type = int;

      explicit no_default( int );
      auto end() -> int;
      void insert( int, int );
   };

   struct push_back_only
   {
      using value_type = int;

      void push_back( int );
   };

   struct collection_probe
   {};

   struct zero_columns
   {};

   struct nullable
   {
      static auto from_taopq( std::optional< int >&& ) -> nullable;
   };

   struct immovable
   {
      immovable() = default;
      immovable( const immovable& ) = delete;
      immovable( immovable&& ) = delete;
      ~immovable() = default;

      auto operator=( const immovable& ) -> immovable& = delete;
      auto operator=( immovable&& ) -> immovable& = delete;
      auto operator<=>( const immovable& ) const = default;

      static auto from_taopq( int ) -> immovable;
   };

   struct move_only
   {
      move_only() = default;
      explicit move_only( move_only&& ) = default;
      auto operator<=>( const move_only& ) const = default;

      static auto from_taopq( int ) -> move_only;
   };

   struct hash
   {
      auto operator()( const auto& ) const noexcept -> std::size_t
      {
         return 0;
      }
   };

   struct nullable_immovable
   {
      immovable value;
   };

   struct label
   {
      std::string text;

      [[nodiscard]] auto to_taopq() const noexcept -> std::string_view
      {
         return text;
      }
   };

   struct label_view
   {
      std::string_view text;
   };

   struct length
   {
      std::size_t value;

      static auto from_taopq( const std::string_view text ) noexcept -> length
      {
         return { text.size() };
      }
   };

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

static_assert( tao::pq::result_type< example::user > );
static_assert( !tao::pq::result_type< example::user2 > );  // not registered

template<>
inline constexpr bool tao::pq::is_aggregate_result< example::user_view > = true;

template< typename T >
inline constexpr bool tao::pq::is_aggregate< example::record< T > > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_result< example::mixed > = true;

template<>
struct tao::pq::bind< example::invalid_binding >
{
   static auto from_taopq( int, int& ) noexcept -> example::invalid_binding;
};

template<>
struct tao::pq::result_traits< example::query_only >
{
   static constexpr bool self_contained = true;
   static void null();  // Row conversions handle NULL themselves.
   static auto from( const row& ) -> example::query_only;
   // An rvalue overload alone does not provide COPY support.
   static auto from( table_row&& ) -> example::query_only;
};

template<>
struct tao::pq::bind< example::query_binding >
{
   static auto from_taopq( example::query_only ) noexcept -> example::query_binding;
};

template<>
struct tao::pq::result_traits< example::copy_only >
{
   static auto from( const table_row& ) -> example::copy_only;
};

template<>
struct tao::pq::result_traits< example::both_conversions >
{
   static auto from( const char* ) -> example::both_conversions;
   static auto from( const row& ) -> example::both_conversions;
};

template<>
struct tao::pq::result_traits< example::wrong_null >
{
   static constexpr bool self_contained = true;
   static auto from( const char* ) -> example::wrong_null;
   static auto null() -> short;
};

template<>
struct tao::pq::result_traits< example::reference_null >
{
   static auto from( const char* ) -> example::reference_null;
   static auto null() -> const example::reference_null&;
};

template<>
struct tao::pq::result_traits< example::wrong_null_with_row >
{
   static auto from( const char* ) -> example::wrong_null_with_row;
   static auto from( const row& ) -> example::wrong_null_with_row;
   static void null();
};

template<>
struct tao::pq::result_traits< example::nullable_immovable >
{
   static auto from( const char* ) -> example::nullable_immovable;
   static auto null() -> example::nullable_immovable;
};

template<>
struct tao::pq::result_traits< example::lvalue_only >
{
   static constexpr bool self_contained = true;

   static auto from( const char*& text ) -> example::lvalue_only
   {
      return { result_traits< int >::from( text ) };
   }

   static auto from( const char*&& ) -> example::lvalue_only = delete;
};

template<>
struct tao::pq::result_traits< example::rvalue_only >
{
   static auto from( const char*&& ) -> example::rvalue_only;
};

template<>
struct tao::pq::result_traits< example::collection_probe >
{
   static constexpr bool self_contained = true;

   template< typename T >
   static auto from( T ) -> example::collection_probe
   {
      static_assert( !std::same_as< T, const char* >, "checking a collection signature must not instantiate the conversion" );
      return {};
   }
};

template<>
struct tao::pq::result_traits< example::zero_columns >
{
   static constexpr std::size_t size = 0;
   static auto from( const row& ) -> example::zero_columns;
};

template<>
inline constexpr char tao::pq::array_delimiter< example::label > = '|';

template<>
struct tao::pq::result_traits< example::label >
{
   static constexpr bool self_contained = true;

   static auto from( const char* text ) -> example::label
   {
      return { text };
   }
};

template<>
struct tao::pq::result_traits< example::label_view >
{
   static auto from( const char* text ) -> example::label_view
   {
      return { text };
   }
};

template<>
inline constexpr bool tao::pq::result_traits_self_contained< example::length > = true;

using tao::pq::self_contained_result_type;

static_assert( !self_contained_result_type< void > );
static_assert( self_contained_result_type< int > );
static_assert( self_contained_result_type< std::string > );
static_assert( self_contained_result_type< tao::pq::binary > );
static_assert( !self_contained_result_type< std::string_view > );
static_assert( !self_contained_result_type< const char* > );
static_assert( self_contained_result_type< std::vector< std::list< std::optional< std::string > > > > );
static_assert( self_contained_result_type< example::user > );
static_assert( !self_contained_result_type< example::user_view > );
static_assert( !self_contained_result_type< std::tuple< std::string_view > > );
static_assert( !self_contained_result_type< std::tuple< int, std::optional< example::user_view > > > );
static_assert( self_contained_result_type< std::vector< example::label > > );
static_assert( tao::pq::result_type< example::label_view > );
static_assert( !self_contained_result_type< example::label_view > );
static_assert( !tao::pq::result_type< std::vector< example::label_view > > );
static_assert( !tao::pq::result_traits< example::length >::self_contained );
static_assert( self_contained_result_type< example::length > );

template< typename T >
consteval auto check_rejected_result() -> bool
{
   static_assert( !tao::pq::result_type< T > );
   static_assert( !self_contained_result_type< T > );
   static_assert( !tao::pq::result_type< std::optional< T > > );
   static_assert( !requires( const tao::pq::result& r ) { r.as< T >(); } );
   static_assert( !requires( const tao::pq::result& r ) { std::move( r ).as< T >(); } );
   static_assert( !requires( const tao::pq::result& r ) { r.optional< T >(); } );
   static_assert( !requires( const tao::pq::result& r ) { r.iter< T >(); } );
   static_assert( !requires( const tao::pq::result& r ) { r.iter< int, T >(); } );
   static_assert( !requires( const tao::pq::result& r ) { r.vector< T >(); } );
   static_assert( !requires( const tao::pq::row& r ) { r.get< T >( 0 ); } );
   static_assert( !requires( const tao::pq::table_row& r ) { r.as< T >(); } );
   static_assert( !requires( tao::pq::table_reader& r ) { r.vector< T >(); } );
   return true;
}

static_assert( check_rejected_result< std::pair< const int&, int > >() );
static_assert( check_rejected_result< std::pair< int, std::string&& > >() );
static_assert( check_rejected_result< std::tuple< int& > >() );
static_assert( check_rejected_result< std::tuple< int, const std::string&, int > >() );
static_assert( check_rejected_result< example::record< int& > >() );
static_assert( check_rejected_result< example::record< const std::string& > >() );
static_assert( check_rejected_result< example::record< int&& > >() );
static_assert( check_rejected_result< example::mixed >() );
static_assert( check_rejected_result< example::no_arguments >() );
static_assert( check_rejected_result< example::mutable_argument >() );
static_assert( check_rejected_result< example::invalid_binding >() );
static_assert( check_rejected_result< example::wrong_return >() );
static_assert( std::convertible_to< short, example::wrong_null > );
static_assert( check_rejected_result< example::wrong_null >() );
static_assert( check_rejected_result< example::wrapped_wrong_null >() );
static_assert( check_rejected_result< example::reference_null >() );
static_assert( check_rejected_result< example::wrong_null_with_row >() );
static_assert( !tao::pq::result_type< std::tuple< example::wrong_null > > );
static_assert( !tao::pq::result_type< std::vector< example::wrong_null > > );
static_assert( check_rejected_result< example::copy_only >() );
static_assert( check_rejected_result< tao::pq::binary_view >() );
static_assert( check_rejected_result< example::recursive_conversion >() );
static_assert( check_rejected_result< example::zero_columns >() );
static_assert( check_rejected_result< std::optional< example::immovable > >() );
static_assert( check_rejected_result< std::tuple< example::immovable > >() );
static_assert( check_rejected_result< std::pair< int, example::immovable > >() );
static_assert( !std::is_convertible_v< const tao::pq::row&, example::mixed > );
static_assert( !tao::pq::result_type< example::invalid_conversion > );
static_assert( !tao::pq::result_type< example::record< std::tuple< int&& > > > );
static_assert( !tao::pq::result_type< example::record< example::mixed > > );
static_assert( !tao::pq::result_type< std::tuple< int, std::optional< example::mixed > > > );
static_assert( !tao::pq::result_type< std::pair< int, std::tuple< const int& > > > );
static_assert( !tao::pq::result_type< std::vector< example::mixed > > );

static_assert( std::is_convertible_v< const tao::pq::row&, example::record< const int > > );
static_assert( self_contained_result_type< example::record< const std::string > > );
static_assert( self_contained_result_type< example::record< example::immovable > > );
static_assert( self_contained_result_type< std::pair< const int, std::string > > );
static_assert( self_contained_result_type< std::tuple< const int > > );
static_assert( self_contained_result_type< std::tuple< const int, const std::string > > );
static_assert( tao::pq::result_type< example::record< const char* > > );
static_assert( !self_contained_result_type< example::record< const char* > > );

using single = example::record< int >;
using nested = std::tuple< std::pair< single, int > >;
static_assert( tao::pq::result_type_direct< example::both_conversions > );
static_assert( !tao::pq::result_type_composite< example::both_conversions > );
static_assert( tao::pq::result_type_direct< example::lvalue_only > );
static_assert( !tao::pq::result_type_direct< example::rvalue_only > );
static_assert( tao::pq::result_type_direct< example::nullable > );
static_assert( nullable_result< example::nullable > );
static_assert( !nullable_result< example::immovable > );
static_assert( !std::convertible_to< example::nullable_immovable, example::nullable_immovable > );
static_assert( tao::pq::result_type_direct< example::nullable_immovable > );
static_assert( tao::pq::result_type_composite< single > );
static_assert( tao::pq::result_type_composite< std::optional< single > > );
static_assert( tao::pq::result_type_composite< std::tuple< single > > );
static_assert( tao::pq::result_type_composite< nested > );
static_assert( tao::pq::result_traits_size< std::tuple< single > > == 1 );
static_assert( tao::pq::result_traits_size< nested > == 2 );
static_assert( self_contained_result_type< std::optional< nested > > );
static_assert( !tao::pq::result_type< std::vector< std::optional< single > > > );
static_assert( !tao::pq::result_type< std::vector< std::tuple< single > > > );
static_assert( tao::pq::result_type< std::vector< example::nullable > > );

template< typename Field, typename T >
concept field_result = requires( const Field& f ) { f.template as< T >(); };

static_assert( field_result< tao::pq::field, std::optional< single > > );
static_assert( field_result< tao::pq::table_field, std::tuple< single > > );
static_assert( field_result< tao::pq::field, example::nullable > );
static_assert( field_result< tao::pq::table_field, example::nullable > );
static_assert( !field_result< tao::pq::field, std::optional< nested > > );
static_assert( !field_result< tao::pq::table_field, std::optional< nested > > );
static_assert( !field_result< tao::pq::field, nested > );
static_assert( !field_result< tao::pq::table_field, nested > );

using borrowed_single = std::tuple< std::optional< example::record< std::string_view > > >;
static_assert( tao::pq::result_type_composite< borrowed_single > );
static_assert( !self_contained_result_type< borrowed_single > );

template< typename R >
consteval auto check_result_lifetime() -> bool
{
   constexpr bool lvalue = std::is_lvalue_reference_v< R >;
   static_assert( requires { std::declval< R >().begin(); } == lvalue );
   static_assert( requires { std::declval< R >().end(); } == lvalue );
   static_assert( requires { std::declval< R >().cbegin(); } == lvalue );
   static_assert( requires { std::declval< R >().cend(); } == lvalue );
   static_assert( requires { std::declval< R >().rbegin(); } == lvalue );
   static_assert( requires { std::declval< R >().rend(); } == lvalue );
   static_assert( requires { std::declval< R >().crbegin(); } == lvalue );
   static_assert( requires { std::declval< R >().crend(); } == lvalue );
   static_assert( requires { std::declval< R >().get( 0, 0 ); } == lvalue );
   static_assert( requires { std::declval< R >().underlying_raw_ptr(); } == lvalue );
   static_assert( requires {
      { std::declval< R >().at( 0 ) } -> std::same_as< tao::pq::row >;
      { std::declval< R >()[ 0 ] } -> std::same_as< tao::pq::row >;
      { std::declval< R >().at( 0 ).template as< int >() } -> std::same_as< int >;
      { std::declval< R >()[ 0 ].at( "name" ).template as< std::string >() } -> std::same_as< std::string >;
      { std::declval< R >()[ 0 ][ 0 ].view() } -> std::same_as< std::string_view >;
   } );
   static_assert( requires {
      { std::declval< R >().command_tag() } -> std::same_as< std::string >;
      { std::declval< R >().type( 0 ) } -> std::same_as< tao::pq::oid >;
      { std::declval< R >().type_modifier( 0 ) } -> std::same_as< int >;
      { std::declval< R >().table( 0 ) } -> std::same_as< tao::pq::oid >;
      { std::declval< R >().table_column( 0 ) } -> std::same_as< int >;
   } );
   static_assert( requires { std::declval< R >().template as< std::string_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as< const char* >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as< example::label_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as< example::user_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as< borrowed_single >(); } == lvalue );
   static_assert( requires { std::declval< R >().template optional< std::string_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template pair< int, const char* >(); } == lvalue );
   static_assert( requires { std::declval< R >().template tuple< int, std::optional< std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template pair< const int, std::string_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template tuple< const std::string_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template iter< const int, std::string >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::vector< std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template vector< std::string_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::list< std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::set< std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::multiset< std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::unordered_set< std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::unordered_multiset< std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template map< int, std::string_view >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::multimap< int, std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::unordered_map< int, std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::unordered_multimap< int, std::string_view > >(); } == lvalue );
   static_assert( requires { std::declval< R >().template map< std::string_view, int >(); } == lvalue );
   static_assert( requires { std::declval< R >().template as_container< std::unordered_map< std::string_view, int > >(); } == lvalue );

   static_assert( requires {
      std::declval< R >().template as< std::string >();
      std::declval< R >().template as< example::length >();
      std::declval< R >().template optional< int >();
      std::declval< R >().template pair< int, std::string >();
      std::declval< R >().template tuple< std::optional< int >, std::string >();
      std::declval< R >().template pair< const int, std::string >();
      std::declval< R >().template tuple< const int >();
      std::declval< R >().template as_container< std::vector< example::user > >();
      std::declval< R >().template as_container< std::unordered_map< int, std::string > >();
      std::declval< R >().template vector< std::string >();
      std::declval< R >().template map< std::string, int >();
   } );
   return true;
}

static_assert( check_result_lifetime< tao::pq::result& >() );
static_assert( check_result_lifetime< const tao::pq::result& >() );
static_assert( check_result_lifetime< tao::pq::result&& >() );
static_assert( check_result_lifetime< const tao::pq::result&& >() );

template< typename R >
consteval auto check_reader_lifetime() -> bool
{
   constexpr bool lvalue = std::is_lvalue_reference_v< R >;
   constexpr bool writable = !std::is_const_v< std::remove_reference_t< R > >;
   static_assert( requires { std::declval< R >().fields(); } == lvalue );
   static_assert( requires { std::declval< R >().get_raw_data(); } == ( lvalue && writable ) );
   static_assert( requires { std::declval< R >().row(); } == ( lvalue && writable ) );
   static_assert( requires { std::declval< R >().begin(); } == ( lvalue && writable ) );
   static_assert( requires { std::declval< R >().cbegin(); } == ( lvalue && writable ) );
   static_assert( requires { std::declval< R >().template iter< int >(); } == ( lvalue && writable ) );
   static_assert( requires { std::declval< R >().template iter< int, std::string_view >(); } == ( lvalue && writable ) );
   static_assert( requires { std::declval< R >().template iter< const int, std::string_view >(); } == ( lvalue && writable ) );
   static_assert( requires { std::declval< R >().columns(); } );
   static_assert( requires { std::declval< R >().has_row(); } );
   static_assert( requires { std::declval< R >().end(); } == writable );
   static_assert( requires { std::declval< R >().cend(); } == writable );
   static_assert( requires { std::declval< R >().template vector< std::string >(); } == writable );
   static_assert( !requires { std::declval< R >().template vector< std::string_view >(); } );
   return true;
}

static_assert( check_reader_lifetime< tao::pq::table_reader& >() );
static_assert( check_reader_lifetime< const tao::pq::table_reader& >() );
static_assert( check_reader_lifetime< tao::pq::table_reader&& >() );
static_assert( check_reader_lifetime< const tao::pq::table_reader&& >() );

template< typename Reader, typename T >
concept can_collect = requires( Reader& reader ) { reader.template as_container< std::vector< T > >(); };

template< typename Reader, typename T >
concept can_vector = requires( Reader& reader ) { reader.template vector< T >(); };

template< typename T, typename U >
concept can_copy_map = requires( tao::pq::table_reader& reader ) { reader.map< T, U >(); };

static_assert( can_collect< tao::pq::result, std::string_view > );
static_assert( can_vector< tao::pq::result, example::user_view > );
static_assert( can_collect< tao::pq::table_reader, example::user > );
static_assert( !can_collect< tao::pq::table_reader, std::string_view > );
static_assert( can_vector< tao::pq::table_reader, example::length > );
static_assert( !can_vector< tao::pq::table_reader, example::user_view > );
static_assert( !can_vector< tao::pq::table_reader, borrowed_single > );
static_assert( !can_vector< tao::pq::table_reader, example::label_view > );
static_assert( can_copy_map< int, std::string > );
static_assert( !can_copy_map< std::string_view, int > );
static_assert( !can_copy_map< int, std::optional< const char* > > );

template< typename T >
consteval auto check_query_only() -> bool
{
   using namespace tao::pq;
   static_assert( self_contained_result_type< T > );
   static_assert( requires( const row& r ) { r.as< T >(); } );
   static_assert( !requires( const table_row& r ) { r.as< T >(); } );
   static_assert( !requires( const table_row& r ) { r.get< T >( 0 ); } );
   static_assert( !requires( const table_row& r ) { r.optional< T >(); } );
   static_assert( !requires( const table_row& r ) { r.optional< T >( 0 ); } );
   static_assert( !requires( const table_row& r ) { r.pair< int, T >(); } );
   static_assert( !requires( const table_row& r ) { r.tuple< T >(); } );
   static_assert( !requires( const table_row& r ) { r.pair< const int, T >(); } );
   static_assert( !requires( const table_row& r ) { r.tuple< const T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< int, T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< const int, T >(); } );
   static_assert( can_collect< result, T > && can_vector< result, T > );
   static_assert( !can_collect< table_reader, T > && !can_vector< table_reader, T > );
   static_assert( !can_copy_map< int, T > );
   if constexpr( result_traits_size< T > == 1 ) {
      static_assert( field_result< field, T > && !field_result< table_field, T > );
      static_assert( !requires( const table_field& f ) { f.optional< T >(); } );
   }
   return true;
}

static_assert( check_query_only< example::query_only >() );
static_assert( check_query_only< std::optional< example::query_only > >() );
static_assert( check_query_only< std::pair< example::query_only, int > >() );
static_assert( check_query_only< std::tuple< example::query_only > >() );
static_assert( check_query_only< example::record< std::tuple< int, example::query_only > > >() );
static_assert( check_query_only< example::query_argument >() );
static_assert( check_query_only< example::query_binding >() );
static_assert( field_result< tao::pq::table_field, example::both_conversions > );

template< typename R >
consteval auto check_convenience() -> bool
{
   static_assert( requires( const R& r ) {
      { r.template pair< const int, std::string >() } -> std::same_as< std::pair< const int, std::string > >;
      { r.template pair< int, volatile int >() } -> std::same_as< std::pair< int, volatile int > >;
      { r.template tuple< const int >() } -> std::same_as< std::tuple< const int > >;
      { r.template tuple< int, const std::string >() } -> std::same_as< std::tuple< int, const std::string > >;
   } );
   static_assert( !requires( const R& r ) { r.template pair< void, int >(); } );
   static_assert( !requires( const R& r ) { r.template tuple< int, void >(); } );
   static_assert( !requires( const R& r ) { r.template pair< const int&, int >(); } );
   static_assert( !requires( const R& r ) { r.template tuple< int&& >(); } );
   using value = example::immovable;
   static_assert( requires( const R& r ) { r.template as< value >(); } );
   static_assert( !requires( const R& r ) { r.template optional< value >(); } );
   static_assert( !requires( const R& r ) { r.template pair< value, int >(); } );
   static_assert( !requires( const R& r ) { r.template tuple< value >(); } );
   static_assert( !requires( const R& r ) { r.template tuple<>(); } );
   return true;
}

static_assert( check_convenience< tao::pq::result >() );
static_assert( check_convenience< tao::pq::row >() );
static_assert( check_convenience< tao::pq::table_row >() );

template< typename T >
consteval auto check_immovable() -> bool
{
   using namespace tao::pq;
   static_assert( requires( const result& r ) { r.iter< T >(); } );
   static_assert( !requires( const result& r ) { r.iter< int, T >(); } );
   static_assert( requires( table_reader& reader ) { reader.iter< T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< int, T >(); } );
   static_assert( !requires( const field& f ) { f.optional< T >(); } );
   static_assert( !requires( const table_field& f ) { f.optional< T >(); } );
   static_assert( !requires( const row& r ) { r.optional< T >( 0 ); } );
   static_assert( !requires( const table_row& r ) { r.optional< T >( 0 ); } );
   return true;
}

static_assert( check_immovable< example::immovable >() );
static_assert( tao::pq::self_contained_result_type< example::immovable > );
static_assert( !tao::pq::result_type< std::vector< example::immovable > > );
static_assert( !tao::pq::result_type< std::list< example::immovable > > );
static_assert( !tao::pq::result_type< std::set< example::immovable > > );
static_assert( !tao::pq::result_type< std::unordered_set< example::immovable, example::hash > > );
static_assert( !tao::pq::result_type< std::vector< std::list< example::immovable > > > );
static_assert( !std::move_constructible< example::move_only > );
static_assert( tao::pq::result_type< std::vector< example::move_only > > );

template< typename Reader, typename C >
concept accepts_container = requires( Reader& reader ) { reader.template as_container< C >(); };

template< typename Reader >
consteval auto check_containers() -> bool
{
   using probe = example::collection_probe;
   static_assert( requires( Reader& r ) {
      { r.template vector< probe >() } -> std::same_as< std::vector< probe > >;
      { r.template map< int, probe >() } -> std::same_as< std::map< int, probe > >;
   } );

   using value = example::immovable;
   static_assert( !can_collect< Reader, value > && !can_vector< Reader, value > );
   static_assert( !accepts_container< Reader, std::deque< value > > );
   static_assert( !accepts_container< Reader, std::list< value > > );
   static_assert( !accepts_container< Reader, std::set< value, std::greater<> > > );
   static_assert( !accepts_container< Reader, std::multiset< value > > );
   static_assert( !accepts_container< Reader, std::unordered_set< value, example::hash > > );
   static_assert( !accepts_container< Reader, std::unordered_multiset< value, example::hash > > );

   // A row can initialize the const key, but the resulting pair cannot be moved into a map.
   using key = example::move_only;
   static_assert( tao::pq::self_contained_result_type< std::pair< const key, int > > );
   static_assert( can_vector< Reader, key > );
   static_assert( requires( Reader& r ) { r.template map< int, key >(); } );
   static_assert( !requires( Reader& r ) { r.template map< key, int >(); } );
   static_assert( !accepts_container< Reader, std::map< key, int > > );
   static_assert( !accepts_container< Reader, std::multimap< key, int, std::greater<> > > );
   static_assert( !accepts_container< Reader, std::unordered_map< key, int, example::hash > > );
   static_assert( !accepts_container< Reader, std::unordered_multimap< key, int, example::hash > > );

   static_assert( accepts_container< Reader, std::deque< int > > );
   static_assert( !accepts_container< Reader, std::array< int, 3 > > );
   static_assert( !accepts_container< Reader, std::forward_list< int > > );
   static_assert( !accepts_container< Reader, std::span< int > > );
   static_assert( !accepts_container< Reader, example::no_default > );
   static_assert( !accepts_container< Reader, example::push_back_only > );
   static_assert( !accepts_container< Reader, int > );
   return true;
}

static_assert( check_containers< tao::pq::result >() );
static_assert( check_containers< tao::pq::table_reader >() );
static_assert( accepts_container< tao::pq::table_reader, std::unordered_map< int, std::string > > );
static_assert( !accepts_container< tao::pq::table_reader, std::unordered_map< std::string_view, int > > );
static_assert( !accepts_container< tao::pq::table_reader, std::multimap< int, std::optional< std::string_view > > > );

template< std::size_t... Is >
consteval auto check_wide_tuple( std::index_sequence< Is... > ) -> bool
{
   using wide = std::tuple< std::conditional_t< Is % 2 == 0, int, single >... >;
   static_assert( tao::pq::result_traits_size< wide > == sizeof...( Is ) );
   static_assert( requires( const tao::pq::table_row& r ) { r.as< wide >(); } );
   static_assert( !requires( const tao::pq::table_row& r ) { r.as< std::tuple< wide, example::query_only > >(); } );
   return true;
}

static_assert( check_wide_tuple( std::make_index_sequence< 128 >() ) );

static_assert( std::derived_from< tao::pq::result_error, tao::pq::error > );
static_assert( std::derived_from< tao::pq::conversion_error, tao::pq::result_error > );
static_assert( !std::derived_from< tao::pq::result_error, tao::pq::sql_error > );

template< typename T >
void check_invalid_conversion( const char* input )
{
   try {
      std::ignore = tao::pq::result_traits< T >::from( input );
      TEST_FAILED;
   }
   catch( const tao::pq::conversion_error& ) {
   }
}

auto main() -> int
{
   for( const auto* input : { "", "-1", "+23", " 23", "23 ", "23x", "pg_class", "4294967296" } ) {
      check_invalid_conversion< tao::pq::oid >( input );
   }

   {
      using values = std::vector< example::lvalue_only >;
      const auto elements = tao::pq::result_traits< values >::from( "{42,7}" );
      TEST_ASSERT( elements.size() == 2 && elements.front().value == 42 && elements.back().value == 7 );
      check_invalid_conversion< values >( "{NULL}" );
   }

   {
      using strings = std::vector< std::string >;
      using matrix = std::vector< strings >;
      using sets = std::vector< std::set< std::string > >;

      TEST_ASSERT( tao::pq::result_traits< strings >::from( "[0:1]={a,b}" ) == strings{ "a", "b" } );
      TEST_ASSERT( tao::pq::result_traits< strings >::from( "[-2147483648:-2147483648]={min}" ) == strings{ "min" } );
      TEST_ASSERT( tao::pq::result_traits< matrix >::from( "[2:3][-1:0]={{a,b},{c,d}}" ) == matrix{ { "a", "b" }, { "c", "d" } } );
      TEST_ASSERT( tao::pq::result_traits< sets >::from( "[0:1][4:5]={{a,a},{b,c}}" ) == sets{ { "a" }, { "b", "c" } } );

      for( const auto* input : { "[", "[]", "[0:1", "[:1]={a}", "[1:]={a}", "[1]={a}", "[1x:1]={a}", "[1:1x]={a}", "[0:0]{a}", "[0:0]=", "[0:0]={}", "[0:0]={a}x" } ) {
         check_invalid_conversion< strings >( input );
      }
      for( const auto* input : { "[1:0]={}", "[2:0]={a}", "[0:1]={a}", "[0:0]={a,b}", "[-2147483649:0]={a}", "[0:2147483648]={a}", "[-2147483648:2147483647]={a}" } ) {
         check_invalid_conversion< strings >( input );
      }
      check_invalid_conversion< strings >( "[0:0][1:1]={a}" );
      check_invalid_conversion< matrix >( "[0:0]={{a}}" );
      check_invalid_conversion< matrix >( "[0:1][1:1]={{a}}" );
      check_invalid_conversion< matrix >( "[0:0][1:2]={{a}}" );
      check_invalid_conversion< matrix >( "[0:1][1:2]={{a,b},{c}}" );
   }

   {
      using strings = std::vector< std::string >;
      using matrix = std::vector< strings >;
      using cube = std::vector< matrix >;
      using sets = std::vector< std::set< std::string > >;

      for( const auto* input : { "", "{", "{a", "{,}", "{,a}", "{a,}", "{a,,b}", "{a,", "{a{b}", "{{a,b}}", "{a,\"b\"c}", "{a\"b}", "{\"a}", "{a\\", "{\"a\\", "{a\\}", "{}x", "{a}x" } ) {
         check_invalid_conversion< strings >( input );
      }
      for( const auto* input : { "{a,b}", "{{a},b}", "{a,{b}}", "{{}}", "{{},{}}", "{{a},}", "{{a},{b,c}}", "{{a,b},{c}}" } ) {
         check_invalid_conversion< matrix >( input );
      }
      check_invalid_conversion< cube >( "{{{a},{b}},{{c,d},{e,f}}}" );
      check_invalid_conversion< cube >( "{{{a},{b}},{{c}}}" );
      check_invalid_conversion< sets >( "{{a,a},{b}}" );
      check_invalid_conversion< std::vector< example::label > >( "{a||b}" );

      TEST_ASSERT( tao::pq::result_traits< matrix >::from( "{}" ).empty() );
      const auto rows = tao::pq::result_traits< sets >::from( "{{a,a},{b,c}}" );
      TEST_ASSERT( rows.size() == 2 );
      TEST_ASSERT( rows.front().size() == 1 );
      TEST_ASSERT( rows.back().size() == 2 );
      const auto values = tao::pq::result_traits< cube >::from( "{{{a},{b}},{{c},{d}}}" );
      TEST_ASSERT( values.at( 1 ).at( 0 ).at( 0 ) == "c" );

      using nullable = std::vector< std::optional< std::string > >;
      const auto nulls = tao::pq::result_traits< nullable >::from( R"({NULL,"NULL",N\ULL,"N\ULL",""})" );
      TEST_ASSERT( nulls == nullable{ std::nullopt, "NULL", "NULL", "NULL", "" } );
      const auto escaped = tao::pq::result_traits< strings >::from( R"({a\,b,\{c\},d\"e,f\\g,"{h,i}","j\"k"})" );
      TEST_ASSERT( escaped == strings{ "a,b", "{c}", "d\"e", "f\\g", "{h,i}", "j\"k" } );
      const auto labels = tao::pq::result_traits< std::vector< example::label > >::from( "{a\\|b|c}" );
      TEST_ASSERT( labels.size() == 2 );
      TEST_ASSERT( labels.front().text == "a|b" );
   }

   {
      using strings = tao::pq::result_traits< std::vector< std::string > >;
      TEST_ASSERT( strings::from( "{a;b,c}" ) == std::vector< std::string >{ "a;b", "c" } );
      TEST_THROWS( strings::from( "{\"a\";\"b\"}" ) );

      using labels = std::vector< std::tuple< example::label > >;
      const auto values = tao::pq::result_traits< labels >::from( "{a;b,c|\"d|e\"}" );
      TEST_ASSERT( values.size() == 2 );
      TEST_ASSERT( std::get< 0 >( values.front() ).text == "a;b,c" );
      TEST_ASSERT( std::get< 0 >( values.back() ).text == "d|e" );
      const tao::pq::parameter_traits< labels > traits( values );
      TEST_ASSERT( std::string_view( traits.value< 0 >() ) == "{\"a;b,c\"|\"d|e\"}" );
   }

   {
      const auto lengths = tao::pq::result_traits< std::vector< example::length > >::from( "{one,two,three}" );
      TEST_ASSERT( lengths.size() == 3 );
      TEST_ASSERT( lengths.front().value == 3 );
      TEST_ASSERT( lengths.back().value == 5 );
   }

   // Use heap-backed strings so a copy cannot reuse the original buffer.
   {
      std::string input( 4096, 'a' );
      const auto* data = input.data();
      const auto result = tao::pq::internal::convert_array_element< std::string >( std::move( input ), false );
      TEST_ASSERT( result.data() == data );
      TEST_ASSERT( result == std::string( 4096, 'a' ) );
   }
   {
      std::string input( 4096, 'b' );
      const auto* data = input.data();
      const auto result = tao::pq::internal::convert_array_element< std::optional< std::string > >( std::move( input ), true );
      TEST_ASSERT( result.has_value() );
      TEST_ASSERT( result->data() == data );
      TEST_ASSERT( *result == std::string( 4096, 'b' ) );
   }

   check_invalid_conversion< int >( "42x" );
   check_invalid_conversion< unsigned long long >( "18446744073709551616" );
   check_invalid_conversion< bool >( "yes" );
   check_invalid_conversion< char >( "ab" );
   check_invalid_conversion< char >( "\x80" );
   check_invalid_conversion< char >( "\xff" );
   check_invalid_conversion< double >( "1.5x" );
   check_invalid_conversion< tao::pq::binary >( "abc" );
   check_invalid_conversion< tao::pq::binary >( "\\xa" );
   check_invalid_conversion< tao::pq::binary >( "\\x0z" );
   check_invalid_conversion< std::vector< int > >( "{1,NULL}" );
   check_invalid_conversion< std::vector< int > >( "{1,x}" );
   return 0;
}
