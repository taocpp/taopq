// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/result_traits.hpp"

#include <array>
#include <compare>
#include <concepts>
#include <cstddef>
#include <deque>
#include <forward_list>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <memory_resource>
#include <optional>
#include <ranges>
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
using tao::pq::test::check_invalid_conversion;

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

   struct flags
   {
      unsigned state : 3;
   };

   struct signed_flags
   {
      int id;
      mutable signed int offset : 5;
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

   template< typename Input >
   struct reference_from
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

   struct no_insertion
   {
      using value_type = int;
   };

   struct hinted_only
   {
      using value_type = int;

      auto end() -> int;
      void insert( int, int );
   };

   struct no_default : hinted_only
   {
      explicit no_default( int );
      void push_back( int );
   };

   struct immovable_container : hinted_only
   {
      immovable_container() = default;
      immovable_container( immovable_container&& ) = delete;
      void push_back( int );
   };

   struct push_back_only
   {
      using value_type = int;

      int total = 0;

      explicit push_back_only() = default;

      void push_back( const int value )
      {
         total += value;
      }
   };

   struct both_insertions : push_back_only
   {
      void insert( int )
      {
         TEST_FAILED;
      }
   };

   struct collection_probe
   {};

   struct incomplete;

   struct abstract
   {
      virtual ~abstract() = 0;
   };

   struct map_key
   {
      int value;

      auto operator<=>( const map_key& ) const = default;
   };

   struct zero_columns
   {};

   template< std::size_t Width >
   struct wide_result
   {};

   using full_width = wide_result< std::numeric_limits< std::size_t >::max() >;

   struct overflowing_record
   {
      full_width value;
      int first;
      int second;
   };

   struct overflowing_conversion
   {
      static auto from_taopq( const full_width&, int, int ) -> overflowing_conversion;
   };

   struct overflowing_binding
   {};

   struct two_column_direct
   {};

   struct runtime_size
   {};

   struct runtime_ownership
   {};

   template< int Size >
   struct signed_size
   {};

   struct integer_ownership
   {};

   struct reference_ownership
   {};

   struct integer_override
   {
      static constexpr int taopq_self_contained = 1;
      static auto from_taopq( int ) -> integer_override;
   };

   struct ownership_override
   {};

   inline auto runtime_value( const auto value ) noexcept
   {
      return value;
   }

   struct nullable
   {
      int value;

      static auto from_taopq( std::optional< int >&& input ) -> nullable
      {
         return { input.value_or( -1 ) };
      }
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

      static auto from_taopq( int ) -> immovable
      {
         return {};
      }
   };

   struct insert_only
   {
      using value_type = immovable;

      std::size_t count = 0;

      void insert( value_type )
      {
         ++count;
      }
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

   struct tagged_value
   {
      static auto from_taopq( int ) -> tagged_value;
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

      static constexpr bool taopq_self_contained = true;

      static auto from_taopq( const std::string_view text ) noexcept -> length
      {
         return { text.size() };
      }
   };

   struct bound_length
   {
      std::size_t value;
   };

   struct conservative
   {
      static constexpr bool taopq_self_contained = false;
      static auto from_taopq( int ) -> conservative;
   };

   struct bound_conservative
   {
      // Only the binding provides the conversion.
      static constexpr bool taopq_self_contained = true;
   };

   struct unrelated_member
   {
      static constexpr bool self_contained = true;
      static auto from_taopq( std::string_view ) -> unrelated_member;
   };

   struct wrapped_length
   {
      static auto from_taopq( length ) -> wrapped_length;
   };

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_result< example::user_view > = true;

template< typename T >
inline constexpr bool tao::pq::is_aggregate< example::record< T > > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_result< example::mixed > = true;

template<>
inline constexpr bool tao::pq::is_aggregate< example::flags > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_result< example::signed_flags > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::no_insertion > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::hinted_only > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::no_default > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::immovable_container > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::push_back_only > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::both_insertions > = true;

template<>
inline constexpr bool tao::pq::is_array_result< example::insert_only > = true;

template<>
struct tao::pq::bind< example::bound_length >
{
   static constexpr bool self_contained = true;

   static auto from_taopq( const std::string_view text ) -> example::bound_length
   {
      return { text.size() };
   }
};

template<>
struct tao::pq::bind< example::bound_conservative >
{
   static constexpr bool self_contained = false;
   static auto from_taopq( int, int ) noexcept -> example::bound_conservative;
};

template<>
struct tao::pq::bind< example::ownership_override >
{
   static inline const bool self_contained = example::runtime_value( true );
   static auto from_taopq( int ) -> example::ownership_override;
};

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
   // Only the rvalue overload returns the required type for COPY.
   static auto from( const table_row& ) -> const example::query_only&;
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

template< typename Input >
struct tao::pq::result_traits< example::reference_from< Input > >
{
   static auto from( Input ) -> const example::reference_from< Input >&;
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
struct tao::pq::result_traits< std::optional< example::nullable_immovable > >
{
   static auto from( const char* ) -> std::optional< example::nullable_immovable >
   {
      return std::optional< example::nullable_immovable >( std::in_place );
   }
};

// The custom optional reads a separate presence tag alongside the value.
template<>
struct tao::pq::result_traits< std::optional< example::tagged_value > >
{
   static constexpr std::size_t size = 2;
   static auto from( const row& ) -> std::optional< example::tagged_value >;
   static auto from( const table_row& ) -> std::optional< example::tagged_value >;
};

template<>
struct tao::pq::result_traits< const example::immovable >
{
   static auto from( const char* ) -> const example::immovable;
};

template<>
struct tao::pq::result_traits< example::immovable& >
{
   static auto from( const char* ) -> example::immovable&;
};

template<>
struct tao::pq::result_traits< const example::immovable& >
{
   static auto from( const char* ) -> const example::immovable&;
};

template<>
struct tao::pq::result_traits< example::immovable&& >
{
   static auto from( const char* ) -> example::immovable&&;
};

#if __cpp_lib_optional >= 202506L
template<>
struct tao::pq::result_traits< std::optional< const example::immovable& > >
{
   static auto from( const char* ) -> std::optional< const example::immovable& >
   {
      static const example::immovable value;
      return value;
   }
};
#endif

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
struct tao::pq::result_traits< std::pair< const example::map_key, const int& > >
{
   static constexpr bool self_contained = true;

   static auto from( const char* text ) -> std::pair< const example::map_key, const int& >
   {
      static constexpr int value = 42;
      return { example::map_key{ result_traits< int >::from( text ) }, value };
   }
};

template<>
struct tao::pq::result_traits< example::zero_columns >
{
   static constexpr std::size_t size = 0;
   static auto from( const row& ) -> example::zero_columns;
};

template< std::size_t Width >
struct tao::pq::result_traits< example::wide_result< Width > >
{
   static constexpr std::size_t size = Width;
   static constexpr bool self_contained = true;
   static auto from( const row& ) -> example::wide_result< Width >;
   static auto from( const table_row& ) -> example::wide_result< Width >;
};

template<>
inline constexpr bool tao::pq::is_aggregate_result< example::overflowing_record > = true;

template<>
struct tao::pq::bind< example::overflowing_binding >
{
   static auto from_taopq( int, example::full_width, int ) noexcept -> example::overflowing_binding;
};

template<>
struct tao::pq::result_traits< example::two_column_direct >
{
   static constexpr std::size_t size = 2;
   static auto from( const char* ) -> example::two_column_direct;
};

template<>
struct tao::pq::result_traits< example::runtime_size >
{
   static inline const std::size_t size = example::runtime_value( 1U );
   static auto from( const row& ) -> example::runtime_size;
};

template<>
struct tao::pq::result_traits< example::runtime_ownership >
{
   static inline const bool self_contained = example::runtime_value( true );
   static auto from( const char* ) -> example::runtime_ownership;
   static auto from( const row& ) -> example::runtime_ownership;
};

template< int Size >
struct tao::pq::result_traits< example::signed_size< Size > >
{
   static constexpr auto size = Size;
   static auto from( const row& ) -> example::signed_size< Size >;
};

template<>
struct tao::pq::result_traits< example::integer_ownership >
{
   static constexpr int self_contained = 1;
   static auto from( const char* ) -> example::integer_ownership;
};

template<>
struct tao::pq::result_traits< example::reference_ownership >
{
   static constexpr auto& self_contained = result_traits< int >::self_contained;
   static auto from( const char* ) -> example::reference_ownership;
};

using characters = std::vector< char >;

template<>
inline constexpr bool tao::pq::is_array_result< characters > = false;

template<>
inline constexpr char tao::pq::array_delimiter< characters > = ';';

template<>
struct tao::pq::result_traits< characters >
{
   static constexpr bool self_contained = true;

   static auto from( const char* text ) -> characters
   {
      const std::string_view value( text );
      return { value.begin(), value.end() };
   }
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

using tao::pq::self_contained_result_type;

static_assert( !self_contained_result_type< void > );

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
   static_assert( !requires( const tao::pq::result& r ) { std::move( r ).vector< T >(); } );
   static_assert( !requires( const tao::pq::result& r ) { std::move( r ).as_container< std::vector< T > >(); } );
   static_assert( !requires( const tao::pq::row& r ) { r.get< T >( 0 ); } );
   static_assert( !requires( const tao::pq::field& f ) { f.as< T >(); } );
   static_assert( !requires( const tao::pq::table_row& r ) { r.as< T >(); } );
   static_assert( !requires( const tao::pq::table_field& f ) { f.as< T >(); } );
   static_assert( !requires( tao::pq::table_reader& r ) { r.vector< T >(); } );
   return true;
}

static_assert( check_rejected_result< std::pair< const int&, int > >() );
static_assert( check_rejected_result< std::pair< int, std::string&& > >() );
static_assert( check_rejected_result< std::tuple<> >() );
static_assert( check_rejected_result< std::tuple< int& > >() );
static_assert( check_rejected_result< std::tuple< int, const std::string&, int > >() );
static_assert( check_rejected_result< example::user2 >() );  // not registered
static_assert( check_rejected_result< example::record< int& > >() );
static_assert( check_rejected_result< example::record< const std::string& > >() );
static_assert( check_rejected_result< example::record< int&& > >() );
static_assert( check_rejected_result< example::mixed >() );
// Reading 8 into state would silently truncate it to 0. Binding a stored value is safe.
static_assert( tao::pq::parameter_type_direct< example::flags > );
static_assert( check_rejected_result< example::flags >() );
static_assert( check_rejected_result< example::signed_flags >() );
static_assert( check_rejected_result< example::record< example::flags > >() );
static_assert( check_rejected_result< example::no_arguments >() );
static_assert( check_rejected_result< example::mutable_argument >() );
static_assert( check_rejected_result< example::invalid_binding >() );
static_assert( check_rejected_result< example::wrong_return >() );
static_assert( check_rejected_result< example::reference_from< const char* > >() );
static_assert( check_rejected_result< example::reference_from< const tao::pq::row& > >() );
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
static_assert( check_rejected_result< example::two_column_direct >() );
static_assert( check_rejected_result< example::runtime_size >() );
static_assert( check_rejected_result< example::runtime_ownership >() );
static_assert( check_rejected_result< example::signed_size< 1 > >() );
static_assert( check_rejected_result< example::signed_size< -1 > >() );
static_assert( check_rejected_result< example::integer_ownership >() );
static_assert( check_rejected_result< example::reference_ownership >() );
static_assert( check_rejected_result< example::integer_override >() );
static_assert( check_rejected_result< example::ownership_override >() );
static_assert( !tao::pq::result_type< std::vector< example::runtime_ownership > > );
static_assert( !tao::pq::result_type< std::pair< int, example::runtime_size > > );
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

using single = example::record< int >;
using nested = std::tuple< std::pair< single, int > >;
using borrowed_single = std::tuple< std::optional< example::record< std::string_view > > >;

namespace
{
   using namespace tao::pq::test;
   using enum conversion;
   using enum lifetime;

   template< typename T >
   concept accepts_offsets = requires( const tao::pq::row& row ) {
      tao::pq::result_traits< T >::from( row, std::make_index_sequence< tao::pq::result_traits_size< T > >{} );
   };

   static_assert( !accepts_offsets< std::tuple< int, int > > );
   static_assert( !accepts_offsets< example::user_view > );
   static_assert( !accepts_offsets< example::length > );

   template< typename T >
   concept exposes_dt = requires { typename tao::pq::result_traits< T >::DT; };

   template< typename T >
   concept exposes_du = requires { typename tao::pq::result_traits< T >::DU; };

   static_assert( !exposes_dt< std::pair< int, int > > );
   static_assert( !exposes_du< std::pair< int, int > > );
   static_assert( !exposes_dt< std::tuple< int > > );

   constexpr auto max_width = std::numeric_limits< std::size_t >::max();
   using exact = std::pair< const example::wide_result< max_width - 1 >, int >;
   static_assert( check_result< exact, composite, self_contained, max_width >() );
   static_assert( check_result< std::tuple< std::optional< exact > >, composite, self_contained, max_width >() );

   // A sum can wrap to zero or to a positive width that would even allow field access.
   static_assert( check_rejected_result< std::pair< example::full_width, int > >() );
   static_assert( check_rejected_result< std::pair< exact, std::pair< int, int > > >() );
   static_assert( check_rejected_result< std::tuple< example::full_width, int, int > >() );
   static_assert( check_rejected_result< std::tuple< int, std::optional< exact >, int, int > >() );
   static_assert( check_rejected_result< example::overflowing_record >() );
   static_assert( check_rejected_result< example::overflowing_conversion >() );
   static_assert( check_rejected_result< example::overflowing_binding >() );

   static_assert( check_result< std::pair< const int, std::string >, composite, self_contained, 2 >() );
   static_assert( check_result< std::pair< std::string_view, std::pair< int, int > >, composite, borrowed, 3 >() );

   // A singleton tuple preserves its element's conversion, even for a one-column row.
   static_assert( check_result< std::tuple< int >, direct, self_contained >() );
   static_assert( check_result< std::tuple< const int >, direct, self_contained >() );
   static_assert( check_result< std::tuple< std::optional< int > >, nullable_direct, self_contained >() );
   static_assert( check_result< std::tuple< std::string_view >, direct, borrowed >() );
   static_assert( check_result< std::tuple< single >, composite, self_contained >() );
   static_assert( check_vector< std::tuple< single > >() );
   static_assert( check_result< borrowed_single, composite, borrowed >() );
   static_assert( check_vector< borrowed_single >() );
   static_assert( check_with_optional< nested, composite, self_contained, 2 >() );
   static_assert( check_result< std::tuple< const int, const std::string >, composite, self_contained, 2 >() );
   static_assert( check_result< std::tuple< int, std::optional< example::user_view > >, composite, borrowed, 3 >() );

   static_assert( check_result< example::user, composite, self_contained, 3 >() );
   static_assert( check_vector< example::user >() );
   static_assert( check_result< example::user_view, composite, borrowed, 2 >() );
   static_assert( check_vector< example::user_view >() );
   static_assert( check_with_optional< single, composite, self_contained >() );
   static_assert( check_with_optional< example::record< std::string_view >, composite, borrowed >() );
   static_assert( check_result< example::record< const std::string >, composite, self_contained >() );
   static_assert( check_result< example::record< const char* >, composite, borrowed >() );
   static_assert( check_result< example::record< example::immovable >, composite, self_contained >() );

   // Composing traits must honor the explicit override of the inferred lifetime.
   static_assert( tao::pq::result_traits< example::length >::self_contained );
   static_assert( tao::pq::result_traits< example::bound_length >::self_contained );
   static_assert( check_with_optional< example::bound_length, direct, self_contained >() );
   static_assert( check_with_optional< example::conservative, direct, borrowed >() );
   static_assert( check_result< example::bound_conservative, composite, borrowed, 2 >() );
   static_assert( check_result< example::unrelated_member, direct, borrowed >() );
   static_assert( check_with_optional< example::length, direct, self_contained >() );
   static_assert( self_contained_result_type< std::pair< const example::length, example::length > > );
   static_assert( self_contained_result_type< std::tuple< example::length > > );
   static_assert( self_contained_result_type< std::tuple< int, example::length > > );
   static_assert( self_contained_result_type< example::record< example::length > > );
   static_assert( self_contained_result_type< example::wrapped_length > );

   static_assert( check_result< example::immovable, direct, self_contained >() );
   static_assert( check_with_optional< example::move_only, direct, self_contained >() );
   static_assert( check_with_optional< example::nullable, nullable_direct, self_contained >() );

   static_assert( check_result< example::both_conversions, direct, borrowed >() );
   static_assert( check_result< example::nullable_immovable, nullable_direct, borrowed >() );
   static_assert( check_result< example::label_view, direct, borrowed >() );
   static_assert( check_vector< example::label_view >() );
   static_assert( check_with_optional< example::lvalue_only, direct, self_contained >() );
}  // namespace

static_assert( !tao::pq::result_type_direct< example::rvalue_only > );
static_assert( !std::convertible_to< example::nullable_immovable, example::nullable_immovable > );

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
consteval auto check_copy_row_access() -> bool
{
   static_assert( !requires( R& reader ) { reader.fields(); } );
   static_assert( requires( R& reader ) { reader.row().fields(); } );
   static_assert( requires( const R& reader ) { reader.row().fields(); } );
   static_assert( !requires { std::declval< R&& >().row(); } );
   static_assert( !requires { std::declval< const R&& >().row(); } );
   return true;
}

static_assert( check_copy_row_access< tao::pq::table_reader >() );
static_assert( check_copy_row_access< tao::pq::nonblocking_table_reader >() );

template< typename R >
consteval auto check_reader_lifetime() -> bool
{
   constexpr bool lvalue = std::is_lvalue_reference_v< R >;
   constexpr bool writable = !std::is_const_v< std::remove_reference_t< R > >;
   static_assert( requires { std::declval< R >().get_raw_data(); } == ( lvalue && writable ) );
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
   static_assert( requires { std::declval< R >().template as_container< std::list< int > >(); } == writable );
   static_assert( requires { std::declval< R >().template map< int, std::string >(); } == writable );
   static_assert( !requires { std::declval< R >().template vector< std::string_view >(); } );
   return true;
}

static_assert( check_reader_lifetime< tao::pq::table_reader& >() );
static_assert( check_reader_lifetime< const tao::pq::table_reader& >() );
static_assert( check_reader_lifetime< tao::pq::table_reader&& >() );
static_assert( check_reader_lifetime< const tao::pq::table_reader&& >() );

template< typename T, typename U >
concept can_copy_map = requires( tao::pq::table_reader& reader ) { reader.map< T, U >(); };

static_assert( can_copy_map< int, std::string > );
static_assert( !can_copy_map< std::string_view, int > );
static_assert( !can_copy_map< int, std::optional< const char* > > );

template< typename T, std::size_t Columns >
consteval auto check_query_only() -> bool
{
   using namespace tao::pq;
   static_assert( test::check_result< T, test::conversion::query_only, test::lifetime::self_contained, Columns >() );
   static_assert( test::check_vector< T >() );
   static_assert( !requires( const table_field& f ) { f.optional< T >(); } );
   static_assert( !requires( const table_row& r ) { r.optional< T >(); } );
   static_assert( !requires( const table_row& r ) { r.optional< T >( 0 ); } );
   static_assert( !requires( const table_row& r ) { r.pair< int, T >(); } );
   static_assert( !requires( const table_row& r ) { r.tuple< T >(); } );
   static_assert( !requires( const table_row& r ) { r.pair< const int, T >(); } );
   static_assert( !requires( const table_row& r ) { r.tuple< const T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< int, T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< const int, T >(); } );
   static_assert( !can_copy_map< int, T > );
   return true;
}

static_assert( check_query_only< example::query_only, 1 >() );
static_assert( check_query_only< std::optional< example::query_only >, 1 >() );
static_assert( check_query_only< std::pair< example::query_only, int >, 2 >() );
static_assert( check_query_only< std::tuple< example::query_only >, 1 >() );
static_assert( check_query_only< example::record< std::tuple< int, example::query_only > >, 2 >() );
static_assert( check_query_only< example::query_argument, 2 >() );
static_assert( check_query_only< example::query_binding, 1 >() );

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

// Row and field helpers use the registered optional conversion. A result
// must be able to construct the optional from the converted value itself.
template< typename T, bool Expected >
consteval auto check_custom_optional() -> bool
{
   using namespace tao::pq;
   static_assert( result_type_direct< T > );
   static_assert( !requires( const result& r ) { r.optional< T >(); } );
   static_assert( requires( const row& r ) { r.optional< T >(); } == Expected );
   static_assert( requires( const row& r ) { r.optional< T >( 0 ); } == Expected );
   static_assert( requires( const field& f ) { f.optional< T >(); } == Expected );
   static_assert( requires( const table_row& r ) { r.optional< T >(); } == Expected );
   static_assert( requires( const table_row& r ) { r.optional< T >( 0 ); } == Expected );
   static_assert( requires( const table_field& f ) { f.optional< T >(); } == Expected );
   return true;
}

static_assert( check_custom_optional< example::nullable_immovable, true >() );
static_assert( check_custom_optional< example::immovable&, false >() );
static_assert( check_custom_optional< example::immovable&&, false >() );
#if __cpp_lib_optional >= 202506L
static_assert( check_custom_optional< const example::immovable&, true >() );
#else
static_assert( check_custom_optional< const example::immovable&, false >() );
#endif

template< typename Source >
concept reads_tagged_optional = requires( const Source& source ) { source.template optional< example::tagged_value >(); };

static_assert( reads_tagged_optional< tao::pq::row > );
static_assert( reads_tagged_optional< tao::pq::table_row > );
static_assert( !reads_tagged_optional< tao::pq::field > );
static_assert( !reads_tagged_optional< tao::pq::table_field > );

template< typename T >
consteval auto check_iteration_type() -> bool
{
   using query = decltype( std::declval< const tao::pq::result& >().iter< T >() );
   using copy = decltype( std::declval< tao::pq::table_reader& >().iter< T >() );
   static_assert( std::ranges::random_access_range< const query > );
   static_assert( std::ranges::input_range< const copy > && !std::ranges::forward_range< copy > );
   static_assert( std::same_as< std::ranges::range_reference_t< const query >, T > );
   static_assert( std::same_as< std::ranges::range_reference_t< const copy >, T > );
   static_assert( std::same_as< decltype( std::declval< const query& >()[ 0 ] ), T > );
   static_assert( std::same_as< std::ranges::range_value_t< query >, std::remove_cvref_t< T > > );
   static_assert( std::same_as< std::ranges::range_value_t< copy >, std::remove_cvref_t< T > > );
   return true;
}

static_assert( check_iteration_type< example::immovable >() );
static_assert( check_iteration_type< const example::immovable >() );
static_assert( check_iteration_type< example::immovable& >() );
static_assert( check_iteration_type< const example::immovable& >() );
static_assert( check_iteration_type< example::immovable&& >() );

template< typename T >
consteval auto check_immovable() -> bool
{
   using namespace tao::pq;
   static_assert( !requires( const result& r ) { r.iter< int, T >(); } );
   static_assert( !requires( table_reader& reader ) { reader.iter< int, T >(); } );
   static_assert( !requires( const field& f ) { f.optional< T >(); } );
   static_assert( !requires( const table_field& f ) { f.optional< T >(); } );
   static_assert( !requires( const row& r ) { r.optional< T >( 0 ); } );
   static_assert( !requires( const table_row& r ) { r.optional< T >( 0 ); } );
   return true;
}

static_assert( check_immovable< example::immovable >() );
static_assert( !tao::pq::result_type< std::vector< example::immovable > > );
static_assert( !tao::pq::result_type< std::list< example::immovable > > );
static_assert( !tao::pq::result_type< std::set< example::immovable > > );
static_assert( !tao::pq::result_type< std::unordered_set< example::immovable, example::hash > > );
static_assert( !tao::pq::result_type< std::vector< std::list< example::immovable > > > );
static_assert( !std::move_constructible< example::move_only > );

template< typename Reader, typename C >
concept accepts_container = requires( Reader& reader ) { reader.template as_container< C >(); };

template< typename R, typename T >
consteval auto check_rejected_shortcuts() -> bool
{
   static_assert( !requires { std::declval< R >().template vector< T >(); } );
   static_assert( !requires { std::declval< R >().template map< T, int >(); } );
   static_assert( !requires { std::declval< R >().template map< int, T >(); } );
   return true;
}

template< typename R >
consteval auto check_container_shortcuts() -> bool
{
   static_assert( check_rejected_shortcuts< R, void >() );
   static_assert( check_rejected_shortcuts< R, int& >() );
   static_assert( check_rejected_shortcuts< R, int&& >() );
   static_assert( check_rejected_shortcuts< R, void() >() );
   static_assert( check_rejected_shortcuts< R, example::incomplete >() );
   static_assert( check_rejected_shortcuts< R, example::abstract >() );
   static_assert( !requires { std::declval< R >().template vector< const int >(); } );
   static_assert( !requires { std::declval< R >().template vector< volatile int >(); } );

   // A custom conversion can supply the entire map entry, including a reference.
   using key = example::map_key;
   static_assert( !tao::pq::result_type< key > );
   using vector = std::pmr::vector< int >;
   using map = std::pmr::map< int, int, std::greater<> >;
   static_assert( requires {
      { std::declval< R >().template vector< int, vector::allocator_type >() } -> std::same_as< vector >;
      { std::declval< R >().template map< int, int, std::greater<>, map::allocator_type >() } -> std::same_as< map >;
      { std::declval< R >().template map< const int, const int >() } -> std::same_as< std::map< const int, const int > >;
      { std::declval< R >().template map< key, const int& >() } -> std::same_as< std::map< key, const int& > >;
   } );
   return true;
}

static_assert( check_container_shortcuts< const tao::pq::result& >() );
static_assert( check_container_shortcuts< tao::pq::result&& >() );
static_assert( check_container_shortcuts< tao::pq::table_reader& >() );

template< typename Reader >
consteval auto check_containers() -> bool
{
   using probe = example::collection_probe;
   static_assert( requires( Reader& r ) {
      { r.template as_container< std::vector< probe > >() } -> std::same_as< std::vector< probe > >;
      { r.template vector< probe >() } -> std::same_as< std::vector< probe > >;
      { r.template as_container< std::map< int, probe > >() } -> std::same_as< std::map< int, probe > >;
      { r.template map< int, probe >() } -> std::same_as< std::map< int, probe > >;
   } );

   using value = example::immovable;
   static_assert( !requires( Reader& r ) { r.template vector< value >(); } );
   static_assert( !accepts_container< Reader, std::vector< value > > );
   static_assert( !accepts_container< Reader, std::deque< value > > );
   static_assert( !accepts_container< Reader, std::list< value > > );
   static_assert( !accepts_container< Reader, std::set< value, std::greater<> > > );
   static_assert( !accepts_container< Reader, std::multiset< value > > );
   static_assert( !accepts_container< Reader, std::unordered_set< value, example::hash > > );
   static_assert( !accepts_container< Reader, std::unordered_multiset< value, example::hash > > );

   // A row can initialize the const key, but the resulting pair cannot be moved into a map.
   using key = example::move_only;
   static_assert( tao::pq::self_contained_result_type< std::pair< const key, int > > );
   static_assert( requires( Reader& r ) { r.template map< int, key >(); } );
   static_assert( !requires( Reader& r ) { r.template map< key, int >(); } );
   static_assert( !accepts_container< Reader, std::map< key, int > > );
   static_assert( !accepts_container< Reader, std::multimap< key, int, std::greater<> > > );
   static_assert( !accepts_container< Reader, std::unordered_map< key, int, example::hash > > );
   static_assert( !accepts_container< Reader, std::unordered_multimap< key, int, example::hash > > );

   static_assert( !accepts_container< Reader, std::array< int, 3 > > );
   static_assert( !accepts_container< Reader, std::forward_list< int > > );
   static_assert( !accepts_container< Reader, std::span< int > > );
   static_assert( !accepts_container< Reader, example::no_default > );
   static_assert( !accepts_container< Reader, example::immovable_container > );
   static_assert( !accepts_container< Reader, example::push_back_only > );
   static_assert( !accepts_container< Reader, int > );
   return true;
}

static_assert( check_containers< tao::pq::result >() );
static_assert( check_containers< tao::pq::table_reader >() );
static_assert( !accepts_container< tao::pq::table_reader, std::unordered_map< std::string_view, int > > );
static_assert( !accepts_container< tao::pq::table_reader, std::multimap< int, std::optional< std::string_view > > > );

template< std::size_t... Is >
consteval auto check_wide_tuple( std::index_sequence< Is... > ) -> bool
{
   using wide = std::tuple< std::conditional_t< ( Is % 2 ) == 0, int, single >... >;
   static_assert( tao::pq::result_traits_size< wide > == sizeof...( Is ) );
   static_assert( requires( const tao::pq::table_row& r ) { r.as< wide >(); } );
   static_assert( !requires( const tao::pq::table_row& r ) { r.as< std::tuple< wide, example::query_only > >(); } );
   return true;
}

static_assert( check_wide_tuple( std::make_index_sequence< 128 >() ) );

static_assert( std::derived_from< tao::pq::result_error, tao::pq::error > );
static_assert( std::derived_from< tao::pq::conversion_error, tao::pq::result_error > );
static_assert( !std::derived_from< tao::pq::result_error, tao::pq::sql_error > );

namespace
{
   using tao::pq::result_traits;
   using tao::pq::result_type;

   template< typename C >
   concept collects_from_both = requires( const tao::pq::result& rows, tao::pq::table_reader& reader ) {
      { rows.as_container< C >() } -> std::same_as< C >;
      { std::move( rows ).as_container< C >() } -> std::same_as< C >;
      { reader.as_container< C >() } -> std::same_as< C >;
   };

   // These containers collect rows but do not decode a single SQL array.
   template< typename C >
   concept collection_only = collects_from_both< C > && !result_type< C >;

   static_assert( collection_only< std::deque< int > > );
   static_assert( collection_only< std::multiset< int > > );
   static_assert( collection_only< std::unordered_multiset< int > > );
   static_assert( collection_only< std::map< int, int > > );
   static_assert( collection_only< std::multimap< int, int > > );
   static_assert( collection_only< std::unordered_map< int, std::string > > );
   static_assert( collection_only< std::unordered_multimap< int, int > > );
   static_assert( collection_only< std::set< std::pair< int, double > > > );
   static_assert( collection_only< std::set< std::tuple< bool, int, double > > > );
   static_assert( collection_only< example::hinted_only > );

   static_assert( check_rejected_result< example::no_insertion >() );
   static_assert( check_rejected_result< example::no_default >() );
   static_assert( check_rejected_result< example::immovable_container >() );
   static_assert( !result_type< std::vector< example::no_insertion > > );
   static_assert( check_result< example::push_back_only, direct, self_contained >() );
   static_assert( check_result< example::insert_only, direct, self_contained >() );

   static_assert( !result_type< std::array< int, 42 > > );
   static_assert( !result_type< std::array< std::string, 42 > > );
   static_assert( !result_type< std::list< std::string_view > > );
   static_assert( !result_type< std::vector< std::list< std::string_view > > > );
   static_assert( !result_type< std::set< std::tuple<> > > );

   static_assert( check_with_optional< std::vector< std::optional< int > >, direct, self_contained >() );
   static_assert( check_result< std::set< std::tuple< int > >, direct, self_contained >() );
   static_assert( check_result< std::vector< std::list< std::optional< std::string > > >, direct, self_contained >() );
   static_assert( check_result< std::set< std::vector< double > >, direct, self_contained >() );

   template< typename C >
   void check_array()
   {
      static_assert( check_result< C, direct, self_contained >() );
      static_assert( collects_from_both< C > );
      TEST_ASSERT( result_traits< C >::from( "{}" ).empty() );
      TEST_ASSERT( result_traits< C >::from( "{2,1,1}" ) == C{ 2, 1, 1 } );
      check_invalid_conversion< C >( "{1,NULL}" );
      check_invalid_conversion< C >( "{1,x}" );
   }

   void check_array_containers()
   {
      using sum = example::push_back_only;
      TEST_ASSERT( result_traits< sum >::from( "{}" ).total == 0 );
      TEST_ASSERT( result_traits< sum >::from( "{13,29}" ).total == 42 );
      TEST_ASSERT( result_traits< example::both_insertions >::from( "{13,29}" ).total == 42 );
      TEST_ASSERT( result_traits< example::insert_only >::from( "{2,1,1}" ).count == 3 );

      const auto rows = result_traits< std::vector< sum > >::from( "{{1,2},{3,4}}" );
      TEST_ASSERT( ( rows.size() == 2 ) && ( rows[ 0 ].total == 3 ) && ( rows[ 1 ].total == 7 ) );
   }

   void check_array_syntax()
   {
      using strings = std::vector< std::string >;
      using matrix = std::vector< strings >;
      using sets = std::vector< std::set< std::string > >;
      using cube = std::vector< matrix >;
      static_assert( check_result< sets, direct, self_contained >() );

      TEST_ASSERT( result_traits< strings >::from( "[0:1]={a,b}" ) == strings{ "a", "b" } );
      TEST_ASSERT( result_traits< strings >::from( "[-2147483648:-2147483648]={min}" ) == strings{ "min" } );
      TEST_ASSERT( result_traits< matrix >::from( "[2:3][-1:0]={{a,b},{c,d}}" ) == matrix{ { "a", "b" }, { "c", "d" } } );
      TEST_ASSERT( result_traits< sets >::from( "[0:1][4:5]={{a,a},{b,c}}" ) == sets{ { "a" }, { "b", "c" } } );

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

      for( const auto* input : { "", "{", "{a", "{,}", "{,a}", "{a,}", "{a,,b}", "{a,", "{a{b}", "{{a,b}}", "{a,\"b\"c}", "{a\"b}", "{\"a}", "{a\\", "{\"a\\", "{a\\}", "{}x", "{a}x" } ) {
         check_invalid_conversion< strings >( input );
      }
      for( const auto* input : { "{a,b}", "{{a},b}", "{a,{b}}", "{{}}", "{{},{}}", "{{a},}", "{{a},{b,c}}", "{{a,b},{c}}" } ) {
         check_invalid_conversion< matrix >( input );
      }
      check_invalid_conversion< cube >( "{{{a},{b}},{{c,d},{e,f}}}" );
      check_invalid_conversion< cube >( "{{{a},{b}},{{c}}}" );
      check_invalid_conversion< sets >( "{{a,a},{b}}" );

      TEST_ASSERT( result_traits< matrix >::from( "{}" ).empty() );
      TEST_ASSERT( result_traits< sets >::from( "{{a,a},{b,c}}" ) == sets{ { "a" }, { "b", "c" } } );
      TEST_ASSERT( result_traits< cube >::from( "{{{a},{b}},{{c},{d}}}" ) == cube{ { { "a" }, { "b" } }, { { "c" }, { "d" } } } );

      using nullable = std::vector< std::optional< std::string > >;
      check_invalid_conversion< strings >( "{NULL}" );
      const auto nulls = result_traits< nullable >::from( R"({NULL,"NULL",N\ULL,"N\ULL",""})" );
      TEST_ASSERT( nulls == nullable{ std::nullopt, "NULL", "NULL", "NULL", "" } );
      const auto escaped = result_traits< strings >::from( R"({a\,b,\{c\},d\"e,f\\g,"{h,i}","j\"k"})" );
      TEST_ASSERT( escaped == strings{ "a,b", "{c}", "d\"e", "f\\g", "{h,i}", "j\"k" } );
   }

   void check_array_delimiters()
   {
      // Only result conversion treats a vector of characters as one scalar.
      static_assert( tao::pq::is_array_parameter< characters > );
      using words = std::vector< characters >;
      TEST_ASSERT( result_traits< words >::from( "[0:1]={a,b;cd}" ) == words{ { 'a', ',', 'b' }, { 'c', 'd' } } );
      check_invalid_conversion< words >( "{{a,b},{c,d}}" );

      using strings = std::vector< std::string >;
      TEST_ASSERT( result_traits< strings >::from( "{a;b,c}" ) == strings{ "a;b", "c" } );
      check_invalid_conversion< strings >( "{\"a\";\"b\"}" );

      using labels = std::vector< example::label >;
      static_assert( check_result< labels, direct, self_contained >() );
      check_invalid_conversion< labels >( "{a||b}" );
      const auto parsed = result_traits< labels >::from( "{a\\|b|c}" );
      TEST_ASSERT( ( parsed.size() == 2 ) && ( parsed.front().text == "a|b" ) && ( parsed.back().text == "c" ) );

      using wrapped = std::vector< std::tuple< example::label > >;
      const auto values = result_traits< wrapped >::from( "{a;b,c|\"d|e\"}" );
      TEST_ASSERT( values.size() == 2 );
      TEST_ASSERT( std::get< 0 >( values.front() ).text == "a;b,c" );
      TEST_ASSERT( std::get< 0 >( values.back() ).text == "d|e" );
      const tao::pq::parameter_traits< wrapped > traits( values );
      TEST_ASSERT( std::string_view( traits.value< 0 >() ) == "{\"a;b,c\"|\"d|e\"}" );
   }
}  // namespace

auto main() -> int
{
   check_array< std::vector< int > >();
   check_array< std::list< int > >();
   check_array< std::set< int > >();
   check_array< std::unordered_set< int > >();
   check_array_containers();
   check_array_syntax();
   check_array_delimiters();
   TEST_ASSERT( result_traits< std::vector< bool > >::from( "{t,f,f}" ) == std::vector< bool >{ true, false, false } );

   {
      using value = std::tuple< example::nullable >;
      using traits = result_traits< value >;
      TEST_ASSERT( std::get< 0 >( traits::from( "42" ) ).value == 42 );
      TEST_ASSERT( std::get< 0 >( traits::null() ).value == -1 );
      check_invalid_conversion< value >( "42x" );
   }

   {
      const auto value = result_traits< std::optional< example::lvalue_only > >::from( "42" );
      TEST_ASSERT( value && ( value->value == 42 ) );
      using values = std::vector< example::lvalue_only >;
      const auto elements = result_traits< values >::from( "{42,7}" );
      TEST_ASSERT( ( elements.size() == 2 ) && ( elements.front().value == 42 ) && ( elements.back().value == 7 ) );
      check_invalid_conversion< values >( "{NULL}" );
   }

   {
      const auto lengths = result_traits< std::vector< example::length > >::from( "{one,two,three}" );
      TEST_ASSERT( lengths.size() == 3 );
      TEST_ASSERT( lengths.front().value == 3 );
      TEST_ASSERT( lengths.back().value == 5 );

      const auto bound = result_traits< std::vector< example::bound_length > >::from( "{four}" );
      TEST_ASSERT( ( bound.size() == 1 ) && ( bound.front().value == 4 ) );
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

   return 0;
}
