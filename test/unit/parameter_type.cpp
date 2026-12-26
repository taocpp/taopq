// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/parameter_traits.hpp>

// Verify the native specialization before including the umbrella header.
static_assert( tao::pq::parameter_type_direct< tao::pq::oid > );
static_assert( tao::pq::parameter_traits< tao::pq::oid >::type< 0 >() == tao::pq::oid::oid );
static_assert( tao::pq::parameter_traits< Oid >::type< 0 >() == tao::pq::oid::invalid );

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

// The aggregate header must provide the tuple traits used by its implementation.
static_assert( tao::pq::parameter_type_direct< example::flags > );

#include "utils/macros.hpp"

#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <limits>
#include <list>
#include <memory>
#include <new>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include <tao/pq.hpp>
#include <tao/pq/internal/gen.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>

using tao::pq::internal::checked_bytea_length;
using tao::pq::internal::checked_parameter_length;
using tao::pq::internal::is_valid_array_delimiter;

static_assert( is_valid_array_delimiter( ';' ) );
static_assert( is_valid_array_delimiter( '\x7f' ) );
static_assert( !is_valid_array_delimiter( '\0' ) );
static_assert( !is_valid_array_delimiter( '\\' ) );
static_assert( !is_valid_array_delimiter( '\x80' ) );
static_assert( !is_valid_array_delimiter( '\xff' ) );

static_assert( checked_parameter_length( 0 ) == 0 );
static_assert( checked_parameter_length( 1 ) == 1 );
static_assert( checked_parameter_length( std::numeric_limits< int >::max() ) == std::numeric_limits< int >::max() );

using empty_indices = tao::pq::internal::gen<>;
static_assert( std::same_as< empty_indices::outer_sequence, std::index_sequence<> > );
static_assert( std::same_as< empty_indices::inner_sequence, std::index_sequence<> > );

using mixed_indices = tao::pq::internal::gen< 0, 2, 0, 1, 3, 0 >;
static_assert( std::same_as< mixed_indices::outer_sequence, std::index_sequence< 1, 1, 3, 4, 4, 4 > > );
static_assert( std::same_as< mixed_indices::inner_sequence, std::index_sequence< 0, 1, 0, 0, 1, 2 > > );

template< std::size_t Width >
struct wide_parameter
{};

template< std::size_t Width >
struct tao::pq::parameter_traits< wide_parameter< Width > >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const wide_parameter< Width >& )
      : tao::pq::parameter_traits< int >( 0 )
   {}

   static constexpr std::size_t columns = Width;
};

// Converting the input for the traits constructor creates a temporary owner.
struct conversion_proxy
{
   int number;

   operator std::shared_ptr< int >() const
   {
      return std::make_shared< int >( number );
   }
};

template<>
struct tao::pq::parameter_traits< conversion_proxy >
   : tao::pq::parameter_traits< int >
{
   static constexpr bool self_contained = false;
   std::weak_ptr< int > owner;

   explicit parameter_traits( const std::shared_ptr< int >& input )
      : tao::pq::parameter_traits< int >( *input ),
        owner( input )
   {}

   parameter_traits( const parameter_traits& ) = delete;
   parameter_traits( parameter_traits&& ) = delete;

   template< std::size_t I >
   [[nodiscard]] auto value() const& -> const char*
   {
      TEST_ASSERT( !owner.expired() );
      return tao::pq::parameter_traits< int >::value< I >();
   }

   template< std::size_t I >
   void element( std::string& data ) const&
   {
      data += value< I >();
   }

   template< std::size_t I >
   void element( std::string& ) & = delete;

   template< std::size_t I >
   void element( std::string& ) && = delete;
};

struct rvalue_only
{};

template<>
struct tao::pq::parameter_traits< rvalue_only >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( rvalue_only&& )
      : tao::pq::parameter_traits< int >( 42 )
   {}
};

struct converted_input
{
   auto to_taopq() const -> rvalue_only;
};

struct aggregate_input
{
   rvalue_only member;
};

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< aggregate_input > = true;

struct const_input
{};

template<>
struct tao::pq::parameter_traits< const_input >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const const_input& )
      : tao::pq::parameter_traits< int >( 42 )
   {}

   explicit parameter_traits( const_input& )
      : tao::pq::parameter_traits< int >( 13 )
   {}

   parameter_traits( const_input&& ) = delete;
};

struct mutable_only
{};

template<>
struct tao::pq::parameter_traits< mutable_only >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( mutable_only& )
      : tao::pq::parameter_traits< int >( 42 )
   {}
};

template< typename T, bool Direct, bool Bind >
consteval auto check_argument() -> bool
{
   using namespace tao::pq;
   static_assert( parameter_type_direct< T > == Direct );
   static_assert( parameter_type< T > == Direct );
   static_assert( requires( connection& c ) { c.execute( "", std::declval< T >() ); } == Direct );
   static_assert( requires( transaction& tr ) { tr.send( "", std::declval< T >() ); } == Direct );
   static_assert( requires( table_writer& w ) { w.insert( std::declval< T >() ); } == Direct );
   static_assert( requires( nonblocking_table_writer& w ) { w.insert( std::declval< T >() ); } == Direct );
   static_assert( std::constructible_from< table_reader, const std::shared_ptr< transaction >&, std::string, T > == Direct );
   static_assert( requires( const std::shared_ptr< transaction >& tr ) { table_writer::start( tr, "", std::declval< T >() ); } == Direct );
   static_assert( std::constructible_from< parameter<>, T > == Bind );
   static_assert( requires( parameter<>& p ) { p.bind_placeholder( std::declval< T >() ); } == Bind );
   static_assert( requires( parameter<>& p ) { p.bind( std::declval< T >() ); } == Bind );
   static_assert( requires( parameter<>& p ) { p.reset( std::declval< T >() ); } == Bind );
   static_assert( requires( parameter<>& p ) { p.bind_placeholders( std::declval< T >() ); } == Bind );
   static_assert( requires( connection_pool& pool, parameter<>& p ) { pool.execute( "", p, std::declval< T >() ); } == Bind );
   static_assert( requires( pipeline& pl, parameter<>& p ) { pl.send( "", std::declval< T >(), p ); } == Bind );
   return true;
}

static_assert( check_argument< volatile std::string&, false, false >() );
static_assert( check_argument< const_input&, true, true >() );
static_assert( check_argument< const_input, false, true >() );
static_assert( check_argument< mutable_only&, true, false >() );
static_assert( check_argument< const std::tuple< mutable_only& >&, true, true >() );
static_assert( check_argument< std::tuple< const mutable_only& >, false, false >() );
static_assert( check_argument< rvalue_only&, false, false >() );
static_assert( check_argument< rvalue_only, true, false >() );
static_assert( check_argument< std::optional< rvalue_only >, true, false >() );
static_assert( check_argument< std::pair< int, rvalue_only >&, false, false >() );
static_assert( check_argument< std::tuple< rvalue_only >, true, false >() );
static_assert( check_argument< std::vector< rvalue_only >, false, false >() );
static_assert( !tao::pq::parameter_type< converted_input > );
static_assert( !tao::pq::parameter_type< aggregate_input > );
static_assert( check_argument< char ( & )[ 8 ], true, true >() );
static_assert( !tao::pq::parameter_type< volatile tao::pq::parameter<>& > );

template< typename R >
concept range_argument = requires( tao::pq::parameter<>& p, R&& r ) {
   { p.bind_range( std::forward< R >( r ) ) } -> std::same_as< void >;
};

static_assert( range_argument< const std::vector< int >& > );
static_assert( range_argument< std::vector< bool > > );
static_assert( range_argument< std::span< const_input > > );
static_assert( !range_argument< std::span< mutable_only > > );
static_assert( range_argument< std::span< const std::tuple< mutable_only& > > > );
static_assert( range_argument< char ( & )[ 2 ][ 8 ] > );
static_assert( !range_argument< int > );
static_assert( !range_argument< std::vector< rvalue_only > > );
static_assert( !range_argument< std::vector< tao::pq::parameter<> > > );
static_assert( !range_argument< volatile std::string ( & )[ 2 ] > );

template< typename R >
concept array_argument = requires( R&& r ) { tao::pq::as_array( std::forward< R >( r ) ); };

static_assert( array_argument< std::vector< bool > > );
static_assert( array_argument< char ( & )[ 2 ][ 8 ] > );
static_assert( !array_argument< int > );
static_assert( !array_argument< std::vector< rvalue_only > > );
static_assert( !array_argument< std::vector< std::pair< int, int > > > );
static_assert( !array_argument< std::vector< tao::pq::parameter<> > > );
static_assert( !array_argument< tao::pq::binary > );
using encoded_ids = decltype( tao::pq::as_array( std::views::empty< tao::pq::oid > ) );
static_assert( std::same_as< encoded_ids, tao::pq::array_parameter< tao::pq::oid::oid_array > > );
static_assert( std::copyable< encoded_ids > && !std::constructible_from< encoded_ids, std::string > );
static_assert( tao::pq::parameter_type< encoded_ids > && !array_argument< std::vector< encoded_ids > > );
static_assert( tao::pq::parameter_traits< std::optional< encoded_ids > >::type< 0 >() == tao::pq::oid::oid_array );
static_assert( !tao::pq::parameter_type< decltype( std::views::iota( 0, 5 ) ) > );

template< bool Expected, typename S, typename... As >
consteval void check_parameter_count()
{
   using namespace tao::pq;
   static_assert( requires( connection& c, const S& s, const As&... as ) {
      { c.execute( s, as... ) } -> std::same_as< result >;
   } == Expected );
   static_assert( requires( connection_pool& pool, const S& s, const As&... as ) {
      { pool.execute( s, as... ) } -> std::same_as< result >;
   } == Expected );
   static_assert( requires( transaction& tr, const S& s, const As&... as ) {
      { tr.execute( s, as... ) } -> std::same_as< result >;
   } == Expected );
   static_assert( requires( transaction& tr, const S& s, const As&... as ) { tr.send( s, as... ); } == Expected );
   static_assert( requires( pipeline& pl, const S& s, const As&... as ) { pl.send( s, as... ); } == Expected );
   static_assert( std::constructible_from< table_reader, const std::shared_ptr< transaction >&, const S&, const As&... > == Expected );
   static_assert( std::constructible_from< table_writer, const std::shared_ptr< transaction >&, const S&, const As&... > == Expected );
}

template< typename S >
consteval void check_parameter_limits()
{
   using wide = wide_parameter< PQ_QUERY_PARAM_MAX_LIMIT - 2 >;
   check_parameter_count< true, S >();
   check_parameter_count< true, S, wide, std::pair< int, int > >();
   check_parameter_count< false, S, wide, std::pair< int, int >, int >();
   check_parameter_count< false, S, wide_parameter< std::numeric_limits< std::size_t >::max() >, int >();
   // A dynamic list can be partially filled, even when its capacity is the protocol limit.
   check_parameter_count< true, S, tao::pq::parameter< PQ_QUERY_PARAM_MAX_LIMIT >, int >();
   check_parameter_count< false, S, wide, tao::pq::parameter< 1 >, std::pair< int, int >, int >();
}

static_assert( tao::pq::parameter< PQ_QUERY_PARAM_MAX_LIMIT >::capacity() == PQ_QUERY_PARAM_MAX_LIMIT );
static_assert( tao::pq::parameter<>::capacity() == 16 );
static_assert( tao::pq::parameter< 3 >::capacity() == 3 );
static_assert( noexcept( std::declval< const tao::pq::parameter<>& >().size() ) );
static_assert( noexcept( std::declval< const tao::pq::parameter<>& >().empty() ) );
static_assert( noexcept( std::declval< tao::pq::parameter<>& >().bind() ) );
static_assert( !noexcept( std::declval< tao::pq::parameter<>& >().bind( tao::pq::parameter<>{} ) ) );
static_assert( std::is_nothrow_default_constructible_v< tao::pq::parameter<> > );
static_assert( std::is_nothrow_destructible_v< tao::pq::parameter<> > );
static_assert( std::copyable< tao::pq::parameter<> > );
static_assert( std::is_nothrow_copy_constructible_v< tao::pq::parameter<> > );
static_assert( std::is_nothrow_copy_assignable_v< tao::pq::parameter<> > );
static_assert( std::is_nothrow_move_constructible_v< tao::pq::parameter<> > );
static_assert( std::is_nothrow_move_assignable_v< tao::pq::parameter<> > );
static_assert( !std::is_nothrow_constructible_v< tao::pq::parameter< 1 >, tao::pq::parameter< 2 >&& > );
static_assert( !std::is_nothrow_assignable_v< tao::pq::parameter< 1 >&, tao::pq::parameter< 2 >&& > );
static_assert( !std::convertible_to< tao::pq::parameter< 2 >, tao::pq::parameter< 1 > > );
static_assert( !std::is_nothrow_constructible_v< tao::pq::parameter<>, int > );
static_assert( noexcept( std::declval< tao::pq::parameter<>& >().reset() ) );
static_assert( !noexcept( std::declval< tao::pq::parameter<>& >().reset( 42 ) ) );

static_assert( !tao::pq::parameter_type< void > );

static_assert( tao::pq::parameter_type< decltype( tao::pq::null ) > );

static_assert( tao::pq::parameter_type< bool > );

static_assert( tao::pq::parameter_type< char > );
static_assert( tao::pq::parameter_type< signed char > );
static_assert( tao::pq::parameter_type< unsigned char > );
static_assert( !tao::pq::parameter_type< wchar_t > );
static_assert( !tao::pq::parameter_type< char8_t > );
static_assert( !tao::pq::parameter_type< char16_t > );
static_assert( !tao::pq::parameter_type< char32_t > );

static_assert( tao::pq::parameter_type< short > );
static_assert( tao::pq::parameter_type< unsigned short > );
static_assert( tao::pq::parameter_type< int > );
static_assert( tao::pq::parameter_type< unsigned > );
static_assert( tao::pq::parameter_type< long > );
static_assert( tao::pq::parameter_type< unsigned long > );
static_assert( tao::pq::parameter_type< long long > );
static_assert( tao::pq::parameter_type< unsigned long long > );

static_assert( tao::pq::parameter_type< float > );
static_assert( tao::pq::parameter_type< double > );
static_assert( tao::pq::parameter_type< long double > );

static_assert( tao::pq::parameter_type< const char* > );
static_assert( tao::pq::parameter_type< char* > );
static_assert( tao::pq::parameter_type< char ( & )[ 8 ] > );
static_assert( tao::pq::parameter_type< const char ( & )[ 8 ] > );
static_assert( !tao::pq::parameter_type< char ( & )[] > );
static_assert( !tao::pq::parameter_type< const char ( & )[] > );
static_assert( !tao::pq::parameter_type< volatile char ( & )[ 8 ] > );
static_assert( !tao::pq::parameter_type< volatile char* > );
static_assert( !tao::pq::parameter_type< char* volatile& > );
static_assert( !tao::pq::parameter_type< std::nullptr_t > );
static_assert( tao::pq::parameter_type< std::string > );
static_assert( tao::pq::parameter_type< std::string_view > );

static_assert( tao::pq::parameter_type< tao::pq::binary > );
static_assert( tao::pq::parameter_type< tao::pq::binary_view > );

static_assert( tao::pq::parameter_type< std::span< std::byte > > );
static_assert( tao::pq::parameter_type< std::span< std::byte, 42 > > );
static_assert( tao::pq::parameter_type< std::span< const std::byte > > );
static_assert( tao::pq::parameter_type< std::span< const std::byte, 42 > > );
static_assert( tao::pq::parameter_type< std::vector< std::byte > > );

// optional
static_assert( tao::pq::parameter_type< std::optional< int > > );
static_assert( tao::pq::parameter_type< std::optional< std::string > > );

// pair
static_assert( tao::pq::parameter_type< std::pair< bool, int > > );
static_assert( tao::pq::parameter_type< std::pair< int&, const std::string& > > );
static_assert( tao::pq::parameter_type< std::pair< std::string, tao::pq::binary > > );

// tuple
static_assert( !tao::pq::parameter_type< std::tuple<> > );
static_assert( tao::pq::parameter_type< std::tuple< int > > );
static_assert( tao::pq::parameter_type< std::tuple< int&, const std::string& > > );
static_assert( tao::pq::parameter_type< std::tuple< bool, int, float > > );
static_assert( tao::pq::parameter_type< std::tuple< std::string, tao::pq::binary, unsigned > > );

// array
static_assert( tao::pq::parameter_type< std::array< const int, 2 > > );
static_assert( tao::pq::parameter_type< std::array< char[ 4 ], 2 > > );
static_assert( tao::pq::parameter_type< std::array< const char[ 4 ], 2 > > );
static_assert( !tao::pq::parameter_type< std::array< volatile char[ 4 ], 2 > > );
static_assert( !tao::pq::parameter_type< std::span< volatile char[ 4 ] > > );
static_assert( !tao::pq::parameter_type< std::array< const std::pair< int, int >, 2 > > );
static_assert( tao::pq::parameter_type< std::array< int, 42 > > );
static_assert( tao::pq::parameter_type< std::array< std::string, 42 > > );
static_assert( tao::pq::parameter_type< std::list< std::string_view > > );
static_assert( tao::pq::parameter_type< std::set< double > > );
static_assert( tao::pq::parameter_type< std::unordered_set< char > > );
static_assert( !tao::pq::parameter_type< std::set< std::pair< int, double > > > );
static_assert( !tao::pq::parameter_type< std::set< std::tuple<> > > );
static_assert( tao::pq::parameter_type< std::set< std::tuple< int > > > );
static_assert( !tao::pq::parameter_type< std::set< std::tuple< bool, int, double > > > );

// note: vector<T> except for T == std::byte are registered as arrays by default
static_assert( tao::pq::parameter_type< std::vector< bool > > );
static_assert( tao::pq::parameter_type< std::vector< unsigned long long > > );

static_assert( tao::pq::parameter_type< std::vector< std::set< double > > > );
static_assert( tao::pq::parameter_type< std::set< std::vector< double > > > );

// aggregate
namespace example
{
   struct references
   {
      int& id;
      const std::string& name;
   };

   enum class bit : unsigned
   {
      off,
      on
   };

   struct bit_field
   {
      bit value : 1;
   };

   template< typename T, typename Id = int >
   struct record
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
      unsigned int mode : 3;
      char last[ 4 ];
   };

   struct default_reference
   {
      static inline int default_id;
      int& id = default_id;
      char label[ 128 ];
   };

   struct immovable
   {
      int value;

      explicit immovable( const int v ) noexcept
         : value( v )
      {}

      immovable( const immovable& ) = delete;
      immovable( immovable&& ) = delete;

      [[nodiscard]] auto to_taopq() const noexcept -> int
      {
         return value;
      }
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

   struct invalid_aggregate
   {
      int id;
      user2 value;
   };

   struct invalid_conversion
   {
      auto to_taopq() const -> std::tuple< int, user2 >;
   };

   struct invalid_binding
   {};

   struct invalid_free
   {};

   auto to_taopq( const invalid_free& ) -> user2;

   struct recursive_conversion
   {
      auto to_taopq() const -> recursive_conversion;
   };

   struct explicit_copy
   {
      explicit explicit_copy( const explicit_copy& ) noexcept;
      auto to_taopq() const -> int;
   };

   struct private_copy
   {
      auto to_taopq() const -> int;

   private:
      private_copy( const private_copy& );
   };

   struct move_only
   {
      move_only() = default;
      move_only( move_only&& ) noexcept = default;
      auto to_taopq() const -> int;
   };

   template< typename T >
   struct member_result
   {
      auto to_taopq() const noexcept -> T;
   };

   template< typename T >
   struct bound_result
   {};

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

template<>
inline constexpr bool tao::pq::is_aggregate< example::references > = true;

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
      return bit == example::bit::on ? "TRUE" : "FALSE";
   }
};

template< typename T, typename Id >
inline constexpr bool tao::pq::is_aggregate< example::record< T, Id > > = true;

template<>
inline constexpr bool tao::pq::is_aggregate< example::buffers > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< example::default_reference > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< example::invalid_aggregate > = true;

template<>
struct tao::pq::bind< example::invalid_binding >
{
   static auto to_taopq( const example::invalid_binding& ) -> example::user2;
};

template< typename T >
struct tao::pq::bind< example::bound_result< T > >
{
   static auto to_taopq( const example::bound_result< T >& ) noexcept -> T;
};

template< template< typename > typename Adapter >
consteval auto check_conversion_result() -> bool
{
   using namespace tao::pq;
   using invalid = Adapter< const example::immovable& >;
   static_assert( !requires( const invalid& input ) { tao::pq::to_taopq( input ); } );
   static_assert( check_argument< invalid, false, false >() );
   static_assert( !parameter_type< std::optional< invalid > > );
   static_assert( !parameter_type< std::tuple< int, invalid > > );
   static_assert( !parameter_type< std::vector< invalid > > );
   static_assert( !parameter_type< Adapter< const example::private_copy& > > );
   static_assert( !parameter_type< Adapter< const example::explicit_copy& > > );
   static_assert( parameter_type< Adapter< const std::string& > > );
   static_assert( !noexcept( tao::pq::to_taopq( Adapter< const std::string& >{} ) ) );
   static_assert( parameter_type< Adapter< example::move_only&& > > );
   static_assert( noexcept( tao::pq::to_taopq( Adapter< example::move_only&& >{} ) ) );
   static_assert( parameter_type< Adapter< example::immovable > > );
   static_assert( noexcept( tao::pq::to_taopq( Adapter< example::immovable >{} ) ) );
   return true;
}

static_assert( check_conversion_result< example::member_result >() );
static_assert( check_conversion_result< example::bound_result >() );

template< typename T >
consteval auto check_parameter_adapter() -> bool
{
   using traits = tao::pq::parameter_traits< T >;
   static_assert( tao::pq::parameter_type_direct< const T& > );
   static_assert( !std::is_copy_constructible_v< traits > );
   static_assert( !std::is_move_constructible_v< traits > );
   static_assert( !std::is_copy_assignable_v< traits > );
   static_assert( !std::is_move_assignable_v< traits > );
   return true;
}

static_assert( check_parameter_adapter< example::member_result< std::string > >() );
static_assert( check_parameter_adapter< example::bound_result< int > >() );
static_assert( check_parameter_adapter< example::member_result< std::tuple< std::string, int > > >() );
static_assert( check_parameter_adapter< example::bound_result< example::member_result< std::string > > >() );
static_assert( check_parameter_adapter< std::optional< example::member_result< std::string > > >() );
static_assert( check_parameter_adapter< example::bit_field >() );
// Assignment to a tuple of references can write through to the caller's inputs.
static_assert( check_parameter_adapter< example::member_result< std::tuple< int& > > >() );
static_assert( check_parameter_adapter< example::record< int&, int& > >() );
static_assert( std::copyable< tao::pq::parameter_traits< const_input > > );

static_assert( tao::pq::parameter_type< example::references > );
static_assert( !tao::pq::result_type< example::references > );
static_assert( tao::pq::parameter_type< example::record< char[ 8 ] >& > );
static_assert( !tao::pq::result_type< example::record< char[ 8 ] > > );
static_assert( tao::pq::parameter_traits< example::record< char[ 4096 ] > >::columns == 2 );
static_assert( tao::pq::parameter_traits< example::record< const char[ 8 ] > >::columns == 2 );
static_assert( !tao::pq::parameter_type< example::record< int[ 4 ] > > );
static_assert( !tao::pq::result_type< example::record< int[ 4 ] > > );
static_assert( tao::pq::parameter_traits< example::record< example::buffers > >::columns == 8 );
static_assert( !tao::pq::result_type< example::buffers > );
static_assert( tao::pq::parameter_traits< example::default_reference >::columns == 2 );
static_assert( tao::pq::parameter_traits< example::record< char[ 8 ], example::immovable > >::columns == 2 );
static_assert( std::tuple_size_v< decltype( tao::pq::internal::tie_aggregate( std::declval< const example::wide_record& >() ) ) > == 99 );
static_assert( tao::pq::parameter_type< example::user > );
static_assert( !tao::pq::parameter_type< example::user2 > );  // not registered
static_assert( !tao::pq::parameter_type< std::optional< example::user2 > > );
static_assert( !tao::pq::parameter_type< std::pair< int, example::user2 > > );
static_assert( !tao::pq::parameter_type< std::tuple< example::user2 > > );
static_assert( !tao::pq::parameter_type< std::tuple< int, std::optional< example::user2 > > > );
static_assert( !tao::pq::parameter_type< std::vector< std::vector< example::user2 > > > );
static_assert( !tao::pq::parameter_type< std::vector< std::vector< std::pair< int, int > > > > );
static_assert( !tao::pq::parameter_type< std::pair< int, wide_parameter< 0 > > > );
static_assert( !tao::pq::parameter_type< std::tuple< wide_parameter< 0 > > > );
static_assert( !tao::pq::parameter_type< std::pair< int, tao::pq::parameter<> > > );
static_assert( !tao::pq::parameter_type< std::tuple< tao::pq::parameter<> > > );
static_assert( !tao::pq::parameter_type< std::optional< tao::pq::parameter<> > > );
static_assert( !tao::pq::parameter_type< example::invalid_aggregate > );
static_assert( !tao::pq::parameter_type< example::invalid_conversion > );
static_assert( !tao::pq::parameter_type< example::invalid_binding > );
static_assert( !tao::pq::parameter_type< example::invalid_free > );
static_assert( !tao::pq::parameter_type< example::recursive_conversion > );

namespace
{
   template< tao::pq::oid Type, typename T >
   void check_owned_text( const T& input, const std::string_view expected )
   {
      using traits = tao::pq::parameter_traits< T >;
      static_assert( traits::columns == 1 && traits::self_contained );
      static_assert( traits::template type< 0 >() == Type );
      static_assert( traits::template length< 0 >() == 0 && traits::template format< 0 >() == 0 );
      static_assert( noexcept( traits::template type< 0 >() ) && noexcept( traits::template length< 0 >() ) && noexcept( traits::template format< 0 >() ) );
      static_assert( noexcept( std::declval< const traits& >().template value< 0 >() ) );
      static_assert( !std::is_convertible_v< const T&, traits > && !std::is_nothrow_constructible_v< traits, const T& > );

      // Check the destination after the source has been destroyed, including for short strings.
      std::optional< traits > copy;
      {
         const traits original( input );
         copy.emplace( original );
      }
      TEST_ASSERT( copy->template value< 0 >() == expected );
      const traits moved( std::move( *copy ) );
      copy.reset();
      TEST_ASSERT( moved.template value< 0 >() == expected );
      if constexpr( tao::pq::is_array_parameter< T > ) {
         using array = decltype( tao::pq::as_array( input ) );
         using encoded = tao::pq::parameter_traits< array >;
         static_assert( encoded::columns == 1 && !encoded::self_contained );
         static_assert( encoded::template type< 0 >() == Type );
         std::optional< array > snapshot;
         {
            const auto original = tao::pq::as_array( input );
            snapshot.emplace( original );
         }
         const array value( std::move( *snapshot ) );
         snapshot.reset();
         TEST_ASSERT( encoded( value ).template value< 0 >() == expected );
      }
   }

   void check_array_ranges()
   {
      using namespace tao::pq;
      const auto check = []( const auto& array, const std::string_view expected ) {
         using traits = parameter_traits< std::decay_t< decltype( array ) > >;
         TEST_ASSERT( traits( array ).template value< 0 >() == expected );
      };
      check( as_array( std::vector< bool >{ true, false } ), "{TRUE,FALSE}" );
      check( as_array( std::views::empty< int > ), "{}" );
      check( as_array( std::views::iota( 1, 4 ) ), "{1,2,3}" );
      TEST_THROWS( (void)as_array( "abc" ) );

      std::istringstream input( "1 2 3 4" );
      int calls = 0;
      auto values = std::views::istream< int >( input ) | std::views::transform( [ & ]( const int n ) {
                       ++calls;
                       if( n == 3 ) {
                          throw std::runtime_error( "iterator failure" );
                       }
                       return n;
                    } );
      TEST_THROWS( (void)as_array( values ) );
      TEST_ASSERT( calls == 3 );
      const auto last = as_array( values );
      check( last, "{4}" );
      TEST_ASSERT( calls == 4 );
   }

   void check_text_encoding()
   {
      using namespace std::chrono;
      using tao::pq::oid;
      using tao::pq::parameter_traits;
      const auto date = 2024y / February / 29;
      const auto timestamp = sys_time< microseconds >( -1us );
      using dates = std::vector< std::vector< std::optional< year_month_day > > >;
      check_owned_text< oid::date >( date, "2024-02-29" );
      check_owned_text< oid::timestamptz >( timestamp, "1969-12-31 23:59:59.999999+00" );
      check_owned_text< oid::interval >( 1ms, "1000 microseconds" );
      check_owned_text< oid::invalid >( std::vector< int >{}, "{}" );
      check_owned_text< oid::invalid >( std::array< const int, 2 >{ 1, 2 }, "{1,2}" );
      check_owned_text< oid::invalid >( std::array{ conversion_proxy{ 42 } }, "{42}" );
      check_owned_text< oid::invalid >( std::vector< bool >{ true, false }, "{TRUE,FALSE}" );
      using ids = std::array< const oid, 2 >;
      check_owned_text< oid::oid_array >( std::array< const ids, 1 >{ ids{ oid::int4, oid::text } }, "{{23,25}}" );
      check_owned_text< oid::invalid >( std::array< const char[ 4 ], 2 >{ "abc", "d,e" }, R"({"abc","d,e"})" );
      check_owned_text< oid::date_array >( dates{ { date, std::nullopt } }, R"({{"2024-02-29",NULL}})" );

      const parameter_traits< sys_time< microseconds > > instant( timestamp );
      std::string data = "prefix";
      instant.element< 0 >( data );
      TEST_ASSERT( data == R"(prefix"1969-12-31 23:59:59.999999+00")" );
      data.clear();
      instant.copy_to< 0 >( data );
      TEST_ASSERT( data == "1969-12-31 23:59:59.999999+00" );

      std::vector< std::optional< std::string > > values{ "a\"", "b\\", "\t", "NULL", std::nullopt };
      const parameter_traits< decltype( values ) > array( values );
      values.clear();
      TEST_ASSERT( std::string_view( array.value< 0 >() ) == R"({"a\"","b\\",")"
                                                             "\t"
                                                             R"(","NULL",NULL})" );
      data.clear();
      array.element< 0 >( data );
      TEST_ASSERT( data == R"("{\"a\\\"\",\"b\\\\\",\")"
                           "\t"
                           R"(\",\"NULL\",NULL}")" );
      data.clear();
      array.copy_to< 0 >( data );
      TEST_ASSERT( data == R"({"a\\"","b\\\\","\)"
                           "\t"
                           R"(","NULL",NULL})" );
   }

   template< typename T >
   consteval auto check_integer() -> bool
   {
      constexpr tao::pq::parameter_traits< T > low( std::numeric_limits< T >::min() );
      constexpr tao::pq::parameter_traits< T > high( std::numeric_limits< T >::max() );
      return tao::pq::result_traits< T >::from( low.template value< 0 >() ) == std::numeric_limits< T >::min() && tao::pq::result_traits< T >::from( high.template value< 0 >() ) == std::numeric_limits< T >::max();
   }

   static_assert( check_integer< signed char >() );
   static_assert( check_integer< unsigned char >() );
   static_assert( check_integer< short >() );
   static_assert( check_integer< unsigned short >() );
   static_assert( check_integer< int >() );
   static_assert( check_integer< unsigned >() );
   static_assert( check_integer< long >() );
   static_assert( check_integer< unsigned long >() );
   static_assert( check_integer< long long >() );
   static_assert( check_integer< unsigned long long >() );

   struct optional_value
   {
      int number;
   };

   struct view_parameter
   {
      std::string text;

      [[nodiscard]] auto to_taopq() const noexcept -> std::string_view
      {
         return text;
      }
   };

   struct throwing_parameter
   {
      [[nodiscard]] auto to_taopq() const -> int
      {
         throw std::invalid_argument( "conversion failed" );
      }
   };

   struct runtime_type
   {
      tao::pq::oid id;
   };

   struct runtime_format
   {
      int format;
   };

   struct wrapped_metadata
   {
      runtime_type first;
      runtime_format second;
   };

   auto to_taopq( const wrapped_metadata& input ) noexcept
   {
      return std::tie( input.first, input.second );
   }

   struct wrapped_oid
   {
      auto to_taopq() const -> std::tuple< tao::pq::oid >
      {
         return { tao::pq::oid::int4 };
      }
   };

   struct throwing_metadata
   {};

   struct throwing_copy
   {
      throwing_copy() = default;

      // Direct initialization prefers this constructor. Returning by value ignores it.
      explicit throwing_copy( throwing_copy& ) noexcept = default;

      throwing_copy( const throwing_copy& )
      {
         throw std::bad_alloc();
      }

      [[nodiscard]] auto to_taopq() const noexcept -> int
      {
         return 42;
      }
   };

   struct member_reference
   {
      throwing_copy& value;

      [[nodiscard]] auto to_taopq() const noexcept -> throwing_copy&
      {
         return value;
      }
   };

   struct bound_reference
   {
      throwing_copy& value;
   };

   struct invalid_length
   {};

   struct tracked_parameter
   {
      std::shared_ptr< int > value;
   };

   void expect_recursive_mutation( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::logic_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "recursive parameter mutation" );
      }
   }

   struct recursive_binding
   {
      tao::pq::parameter< 2 >& list;

      [[nodiscard]] auto to_taopq() const -> int
      {
         TEST_ASSERT( list.size() == 1 );
         auto copy = list;
         copy.bind( 3 );
         TEST_ASSERT( copy.size() == 2 );
         const tao::pq::parameter<> empty;
         list.bind();
         TEST_ASSERT( list.bind_placeholders().empty() );
         expect_recursive_mutation( [ & ] { list.bind( empty ); } );
         expect_recursive_mutation( [ & ] { list.bind_range( std::span< int >{} ); } );
         expect_recursive_mutation( [ & ] { (void)list.bind_placeholders( empty ); } );
         expect_recursive_mutation( [ & ] { list.bind( 2 ); } );
         expect_recursive_mutation( [ & ] { (void)list.bind_placeholder( 2 ); } );
         expect_recursive_mutation( [ & ] { list.reset( empty ); } );
         expect_recursive_mutation( [ & ] { list.reset( 1, 2 ); } );
         TEST_ASSERT( list.size() == 1 && copy.size() == 2 );
         return 2;
      }
   };

   struct recursive_metadata
   {
      tao::pq::parameter< 2 >& list;
   };

}  // namespace

template<>
struct tao::pq::parameter_traits< recursive_metadata >
   : tao::pq::parameter_traits< int >
{
   tao::pq::parameter< 2 >& list;

   explicit parameter_traits( const recursive_metadata& input )
      : tao::pq::parameter_traits< int >( 42 ),
        list( input.list )
   {}

   template< std::size_t I >
   [[nodiscard]] auto length() const -> int
   {
      list.reset( 42 );
      return 0;
   }
};

template<>
struct tao::pq::bind< bound_reference >
{
   static auto to_taopq( const bound_reference& input ) noexcept -> throwing_copy&
   {
      return input.value;
   }
};

template< tao::pq::oid Type >
struct typed_number
{
   int value;
};

template< tao::pq::oid Type >
struct tao::pq::parameter_traits< typed_number< Type > > final
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const typed_number< Type >& input )
      : tao::pq::parameter_traits< int >( input.value )
   {}

   template< std::size_t I >
   [[nodiscard]] static constexpr auto type() noexcept -> tao::pq::oid
   {
      return Type;
   }
};

template<>
struct tao::pq::parameter_traits< runtime_type >
   : tao::pq::parameter_traits< tao::pq::null_t >
{
   tao::pq::oid id;

   explicit parameter_traits( const runtime_type v )
      : tao::pq::parameter_traits< tao::pq::null_t >( tao::pq::null ),
        id( v.id )
   {}

   template< std::size_t I >
   auto type() const noexcept -> tao::pq::oid
   {
      return id;
   }

   template< std::size_t I >
   static constexpr auto format() noexcept -> int
   {
      return 1;
   }
};

template<>
struct tao::pq::parameter_traits< runtime_format >
   : tao::pq::parameter_traits< tao::pq::null_t >
{
   int code;

   explicit parameter_traits( const runtime_format v )
      : tao::pq::parameter_traits< tao::pq::null_t >( tao::pq::null ),
        code( v.format )
   {}

   template< std::size_t I >
   static constexpr auto type() noexcept -> tao::pq::oid
   {
      return tao::pq::oid::int4;
   }

   template< std::size_t I >
   auto format() const -> int
   {
      return code;
   }
};

template<>
struct tao::pq::parameter_traits< throwing_metadata >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( throwing_metadata /*unused*/ )
      : tao::pq::parameter_traits< int >( 42 )
   {}

   template< std::size_t I >
   static auto type() -> tao::pq::oid
   {
      throw std::invalid_argument( "type" );
   }

   template< std::size_t I >
   static auto format() -> int
   {
      throw std::invalid_argument( "format" );
   }
};

template<>
struct tao::pq::parameter_traits< optional_value >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const optional_value& v ) noexcept
      : tao::pq::parameter_traits< int >( v.number )
   {}

   explicit parameter_traits( optional_value&& v )
      : tao::pq::parameter_traits< int >( v.number )
   {
      if( v.number < 0 ) {
         throw std::invalid_argument( "negative value" );
      }
      v.number = 0;
   }

   // A singleton tuple must pass its element even when the whole tuple is accepted.
   explicit parameter_traits( const std::tuple< optional_value >& /*unused*/ )
      : tao::pq::parameter_traits< int >( -1 )
   {}

   parameter_traits( const parameter_traits& ) = delete;
   parameter_traits( parameter_traits&& ) = delete;
};

namespace
{
   void check_conversion_traits()
   {
      using namespace tao::pq;
      struct source
      {
         auto to_taopq() const noexcept -> example::immovable
         {
            return example::immovable( 42 );
         }
      };
      static_assert( noexcept( parameter_traits< source >( source{} ) ) );
      TEST_ASSERT( parameter_traits< source >( source{} ).value< 0 >() == std::string_view( "42" ) );

      using number = typed_number< oid::int4 >;
      using bound = example::bound_result< number >;
      static_assert( check_parameter_adapter< bound >() );
      static_assert( std::same_as< parameter_traits< bound >::result_t, number > );
      static_assert( parameter_traits< std::optional< bound > >::type< 0 >() == oid::int4 );
      static_assert( parameter_traits< std::vector< bound > >::type< 0 >() == oid::int4_array );

      using traits = parameter_traits< wrapped_metadata >;
      static_assert( traits::columns == 2 && traits::self_contained );
      static_assert( traits::format< 0 >() == 1 && traits::type< 1 >() == oid::int4 );
      const wrapped_metadata input{ { oid::bytea }, { 1 } };
      const traits converted( input );
      static_assert( noexcept( converted.type< 0 >() ) && !noexcept( converted.format< 1 >() ) );
      TEST_ASSERT( converted.type< 0 >() == oid::bytea && converted.format< 1 >() == 1 );
      TEST_ASSERT( converted.value< 0 >() == nullptr && converted.length< 1 >() == 0 );

      using missing = parameter_traits< example::member_result< null_t > >;
      static_assert( missing::value< 0 >() == nullptr && missing::length< 0 >() == 0 );
      std::string data;
      static_assert( noexcept( missing::value< 0 >() ) && !noexcept( missing::element< 0 >( data ) ) );
      missing::element< 0 >( data );
      TEST_ASSERT( data == "NULL" );
      data.clear();
      missing::copy_to< 0 >( data );
      TEST_ASSERT( data == "\\N" );
   }

   void check_composite_metadata()
   {
      using tao::pq::oid;
      using tao::pq::parameter_traits;
      using input = std::pair< oid, std::tuple< runtime_type, runtime_format > >;
      using traits = parameter_traits< std::optional< input > >;
      static_assert( traits::type< 0 >() == oid::oid );
      static_assert( traits::format< 1 >() == 1 );
      static_assert( traits::type< 2 >() == oid::int4 );
      static_assert( parameter_traits< wrapped_oid >::type< 0 >() == oid::oid );

      const traits present( std::optional< input >{ input{ oid::int4, { runtime_type{ oid::bytea }, runtime_format{ 1 } } } } );
      static_assert( noexcept( present.type< 1 >() ) && !noexcept( present.format< 2 >() ) );
      TEST_ASSERT( present.type< 1 >() == oid::bytea && present.format< 2 >() == 1 );
      const traits absent( std::nullopt );
      TEST_ASSERT( absent.type< 1 >() == oid::invalid && absent.format< 2 >() == 0 );
      TEST_ASSERT( absent.value< 1 >() == nullptr && absent.length< 1 >() == 0 );
   }

   void check_composite_buffers()
   {
      using namespace tao::pq;
      using namespace std::string_view_literals;
      using buffers = std::array< char[ 4 ], 1 >;
      using pair = std::pair< const_input, buffers >;
      std::optional< std::tuple< pair > > input( std::in_place );
      auto& buffer = std::get< 0 >( *input ).second.front();
      buffer[ 0 ] = 'a';
      buffer[ 2 ] = 'x';

      // Only the buffer needs mutable access. The sibling has a distinct mutable overload.
      using traits = parameter_traits< decltype( input ) >;
      const traits nested( input );
      TEST_ASSERT( nested.value< 0 >() == "42"sv );
      TEST_ASSERT( nested.value< 1 >() == R"({"a"})"sv );
      TEST_ASSERT( traits( decltype( input )( input ) ).value< 1 >() == R"({"a"})"sv );
      TEST_THROWS( (void)traits( std::as_const( input ) ) );
      const auto tied = std::tie( buffer );
      TEST_ASSERT( parameter_traits< std::decay_t< decltype( tied ) > >( tied ).value< 0 >() == "a"sv );

      struct converted
      {
         [[nodiscard]] auto to_taopq() const -> std::tuple< buffers >
         {
            return std::tuple{ buffers{ "ab" } };
         }
      };
      TEST_ASSERT( parameter_traits< converted >( converted{} ).value< 0 >() == R"({"ab"})"sv );

      // A single-column composite can itself be an array element.
      std::array< std::optional< std::tuple< char[ 4 ] > >, 2 > values;
      auto& first = std::get< 0 >( values.front().emplace() );
      first[ 0 ] = 'a';
      using array_traits = parameter_traits< decltype( values ) >;
      TEST_ASSERT( array_traits( values ).value< 0 >() == R"({"a",NULL})"sv );
      const auto array = as_array( values );
      TEST_ASSERT( parameter_traits< std::decay_t< decltype( array ) > >( array ).value< 0 >() == R"({"a",NULL})"sv );
      TEST_THROWS( (void)array_traits( std::as_const( values ) ) );
      TEST_THROWS( (void)as_array( std::as_const( values ) ) );
      first[ 1 ] = first[ 2 ] = first[ 3 ] = 'b';
      TEST_THROWS( (void)array_traits( values ) );
      TEST_THROWS( (void)as_array( values ) );
   }

   void check_composite_traits()
   {
      using tao::pq::parameter_traits;
      using pair = std::pair< int, optional_value >;
      using single = std::tuple< optional_value >;
      using nested = std::tuple< pair >;
      using borrowed = std::pair< std::tuple< int, const std::string& >, std::optional< pair > >;
      static_assert( parameter_traits< nested >::columns == 2 && parameter_traits< nested >::self_contained );
      static_assert( parameter_traits< borrowed >::columns == 4 && !parameter_traits< borrowed >::self_contained );
      static_assert( parameter_traits< std::pair< int, std::string_view > >::self_contained );
      static_assert( !tao::pq::parameter_type< std::vector< nested > > );

      using pair_storage = std::pair< parameter_traits< int >, parameter_traits< optional_value > >;
      using single_storage = std::tuple< parameter_traits< optional_value > >;
      static_assert( std::is_nothrow_constructible_v< parameter_traits< pair >, const pair& > == std::is_nothrow_constructible_v< pair_storage, const pair& > );
      static_assert( !std::is_nothrow_constructible_v< parameter_traits< pair >, pair&& > );
      static_assert( std::is_nothrow_constructible_v< parameter_traits< single >, const single& > == noexcept( std::make_from_tuple< single_storage >( std::declval< const single& >() ) ) );
      static_assert( !std::is_nothrow_constructible_v< parameter_traits< single >, single&& > );
      static_assert( !std::is_convertible_v< pair, parameter_traits< pair > > );
      static_assert( !std::is_convertible_v< single, parameter_traits< single > > );

      const single input{ optional_value{ 11 } };
      const parameter_traits< single > first( input );
      const parameter_traits< single > second( single{ optional_value{ 22 } } );
      std::string data;
      first.element< 0 >( data );
      second.copy_to< 0 >( data );
      TEST_ASSERT( data == "1122" );

      optional_value value{ 33 };
      const parameter_traits< std::tuple< optional_value& > > ref( std::tie( value ) );
      TEST_ASSERT( value.number == 33 && ref.value< 0 >() == std::string_view( "33" ) );
      const parameter_traits< nested > composite( nested{ pair{ 44, optional_value{ 55 } } } );
      TEST_ASSERT( composite.value< 0 >() == std::string_view( "44" ) );
      TEST_ASSERT( composite.value< 1 >() == std::string_view( "55" ) );
   }

   // Instantiate the function bodies. Checking only the signatures would miss
   // an accidental copy or move of the traits during column expansion.
   [[maybe_unused]] void check_immovable_traits( tao::pq::transaction& tr,
                                                 const tao::pq::prepared& prepared,
                                                 tao::pq::table_writer& writer,
                                                 tao::pq::nonblocking_table_writer& async_writer )
   {
      const auto pair = std::pair( 2, 3 );
      tr.send( "SELECT $1::int, $2::int, $3::int", optional_value{ 1 }, pair );
      tr.send( prepared, optional_value{ 1 }, pair );
      writer.insert( optional_value{ 1 }, pair );
      async_writer.insert( optional_value{ 1 }, pair );
   }
}  // namespace

template<>
struct tao::pq::parameter_traits< tracked_parameter >
   : tao::pq::parameter_traits< int >
{
   std::shared_ptr< int > value_owner;

   explicit parameter_traits( const tracked_parameter& p )
      : tao::pq::parameter_traits< int >( *p.value ),
        value_owner( p.value )
   {}
};

template<>
struct tao::pq::parameter_traits< invalid_length >
   : tao::pq::parameter_traits< tao::pq::binary_view >
{
   explicit parameter_traits( const invalid_length& /*unused*/ )
      : tao::pq::parameter_traits< tao::pq::binary_view >( tao::pq::to_binary_view( "abc", 3 ) )
   {}

   template< std::size_t I >
   [[nodiscard]] static constexpr auto format() noexcept -> int
   {
      return 1;
   }

   template< std::size_t I >
   [[nodiscard]] static constexpr auto length() noexcept -> int
   {
      return -1;
   }
};

static_assert( tao::pq::parameter_traits< view_parameter >::self_contained );
static_assert( tao::pq::parameter_traits< std::optional< view_parameter > >::self_contained );

namespace
{
   void expect_capacity_error( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::length_error& ) {
      }
   }

   void check_range_binding()
   {
      tao::pq::parameter< 5 > params( 1 );
      int conversions = 0;
      auto pairs = std::views::iota( 0, 3 ) | std::views::transform( [ & ]( const int i ) {
                      ++conversions;
                      return std::pair( i, i );
                   } );
      expect_capacity_error( [ & ] { params.bind_range( pairs ); } );
      TEST_ASSERT( params.size() == 1 && conversions == 0 );
      params.bind_range( pairs | std::views::take( 2 ) );
      TEST_ASSERT( params.size() == 5 && conversions == 2 );
      params.bind_range( std::views::empty< int > );
      TEST_ASSERT( params.size() == 5 );

      // Multiplying the range size by the element width would overflow.
      const auto huge = std::views::iota( std::size_t{ 0 }, std::numeric_limits< std::size_t >::max() / 4 + 1 ) | std::views::transform( []( auto ) { return std::tuple( 1, 2, 3, 4 ); } );
      params.reset();
      expect_capacity_error( [ & ] { params.bind_range( huge ); } );
      TEST_ASSERT( params.empty() );

      // An input iterator may consume the excess item while advancing.
      std::istringstream input( "2 3 4 5 6 7" );
      auto stream = std::views::istream< int >( input ) | std::views::transform( [ & ]( int i ) {
                       ++conversions;
                       return i;
                    } );
      static_assert( !std::ranges::forward_range< decltype( stream ) > );
      params.bind( 1 );
      conversions = 0;
      expect_capacity_error( [ & ] { params.bind_range( stream ); } );
      TEST_ASSERT( params.size() == 1 && conversions == 4 );
      int next = 0;
      input >> next;
      TEST_ASSERT( next == 7 );

      // Iteration can run user code before any element is bound.
      auto filtered = std::views::iota( 0, 3 ) | std::views::filter( [ & ]( const int i ) {
                         expect_recursive_mutation( [ & ] { params.bind( 42 ); } );
                         return i != 1;
                      } );
      params.bind_range( filtered );
      TEST_ASSERT( params.size() == 3 );

      const tracked_parameter tracked{ std::make_shared< int >( 42 ) };
      auto failing = std::views::iota( 0, 2 ) | std::views::transform( [ & ]( const int i ) {
                        if( i == 1 ) {
                           TEST_ASSERT( tracked.value.use_count() == 2 );
                           throw std::runtime_error( "iterator failure" );
                        }
                        return tracked;
                     } );
      TEST_THROWS( params.bind_range( failing ) );
      TEST_ASSERT( params.size() == 3 && tracked.value.use_count() == 1 );
      params.bind_range( std::array{ 4, 5 } );
      TEST_ASSERT( params.size() == 5 );
   }
}  // namespace

auto main() -> int
{
   const tao::pq::parameter<> captured( const_input{}, conversion_proxy{ 42 } );
   TEST_ASSERT( captured.size() == 2 );
   const tao::pq::parameter_traits< std::tuple< rvalue_only > > forwarded( std::tuple< rvalue_only >{} );
   TEST_ASSERT( std::string_view( forwarded.value< 0 >() ) == "42" );

   check_text_encoding();
   check_array_ranges();
   {
      example::bit_field input{ example::bit::on };
      const tao::pq::parameter_traits< example::bit_field > traits( input );
      input.value = example::bit::off;
      TEST_ASSERT( traits.value< 0 >() == std::string_view( "TRUE" ) );
   }
   {
      int id = 42;
      const std::string name = "test";
      example::buffers input{ "a", id, "1234567", { id, name }, 5, "bc" };
      using traits = tao::pq::parameter_traits< example::buffers >;
      const traits values( input );
      TEST_ASSERT( values.value< 0 >() == input.first );
      TEST_ASSERT( values.value< 1 >() == std::string_view( "42" ) );
      TEST_ASSERT( values.value< 2 >() == input.second );
      TEST_ASSERT( values.value< 3 >() == std::string_view( "42" ) );
      TEST_ASSERT( values.value< 4 >() == name );
      TEST_ASSERT( values.value< 5 >() == std::string_view( "5" ) );
      TEST_ASSERT( values.value< 6 >() == input.last );
      TEST_THROWS( (void)traits( std::as_const( input ) ) );
   }
   {
      const std::string name = "test";
      example::flags input{ 42, 7, name, -12 };
      const auto members = tao::pq::internal::tie_aggregate( input );
      static_assert( std::same_as< decltype( members ), const std::tuple< const int&, unsigned int, const std::string&, int > > );
      const tao::pq::parameter_traits< example::flags > traits( input );
      input.mode = 0;
      input.offset = 0;
      TEST_ASSERT( &std::get< 0 >( members ) == &input.id );
      TEST_ASSERT( std::get< 1 >( members ) == 7 );
      TEST_ASSERT( &std::get< 2 >( members ) == &name );
      TEST_ASSERT( std::get< 3 >( members ) == -12 );
      TEST_ASSERT( traits.value< 1 >() == std::string_view( "7" ) );
      TEST_ASSERT( traits.value< 3 >() == std::string_view( "-12" ) );
   }
   check_composite_buffers();
   check_composite_traits();
   check_conversion_traits();
   check_composite_metadata();
   check_range_binding();
   check_parameter_limits< std::string >();
   check_parameter_limits< tao::pq::prepared >();

   {
      tao::pq::parameter< 2 > list( 1 );
      expect_recursive_mutation( [ & ] { list.bind( recursive_metadata{ list } ); } );
      TEST_ASSERT( list.size() == 1 );
      list.bind( recursive_binding{ list } );
      TEST_ASSERT( list.size() == 2 );
      list.reset( 1 );
      list.bind_range( std::array{ recursive_binding{ list } } );
      TEST_ASSERT( list.size() == 2 );
      list.reset( 1 );
      list.reset( recursive_binding{ list }, list );
      TEST_ASSERT( list.size() == 2 );
   }
   {
      // Releasing the last owner must expose the committed state, even in a deleter.
      tao::pq::parameter< 2 > list;
      bool released = false;
      int value = 42;
      list.bind( tracked_parameter{ std::shared_ptr< int >( &value, [ & ]( int* ) {
         TEST_ASSERT( list.size() == 2 );
         released = true;
      } ) } );
      list.reset( 1, 2 );
      TEST_ASSERT( released );
   }
   {
      tao::pq::parameter< PQ_QUERY_PARAM_MAX_LIMIT > list( 42 );
      while( list.size() < list.capacity() ) {
         list.bind( list, 1 );
      }
      const tao::pq::parameter<> empty;
      list.bind( empty, empty );
      TEST_ASSERT( list.bind_placeholders( empty ).empty() );
      TEST_ASSERT( list.size() == list.capacity() );
      TEST_THROWS( list.bind( 1 ) );
      tao::pq::parameter< 1 > small( 1 );
      TEST_THROWS( ( small = std::move( list ) ) );
      TEST_ASSERT( list.size() == list.capacity() && small.size() == 1 );
      list.reset( small, small );
      TEST_ASSERT( list.size() == 2 );
   }

   using tao::pq::parameter_traits;
   {
      using traits = parameter_traits< std::optional< throwing_metadata > >;
      static_assert( !noexcept( traits::type< 0 >() ) );
      static_assert( !noexcept( traits::format< 0 >() ) );
      static_assert( noexcept( parameter_traits< std::optional< int > >::type< 0 >() ) );
      static_assert( noexcept( parameter_traits< std::optional< int > >::format< 0 >() ) );
      const auto check = []( const auto operation, const std::string_view expected ) {
         try {
            (void)operation();
            TEST_FAILED;
         }
         catch( const std::invalid_argument& e ) {
            TEST_ASSERT( e.what() == expected );
         }
      };
      check( traits::type< 0 >, "type" );
      check( traits::format< 0 >, "format" );

      struct wrapped
      {
         auto to_taopq() const noexcept -> throwing_metadata
         {
            return {};
         }
      };
      using converted = parameter_traits< wrapped >;
      static_assert( !noexcept( converted::type< 0 >() ) && !noexcept( converted::format< 0 >() ) );
      check( converted::type< 0 >, "type" );
      check( converted::format< 0 >, "format" );

      using nested = std::pair< int, std::tuple< int, throwing_metadata > >;
      const parameter_traits< nested > composite( nested{ 1, { 2, throwing_metadata{} } } );
      static_assert( noexcept( composite.type< 1 >() ) && !noexcept( composite.type< 2 >() ) );
      static_assert( noexcept( composite.format< 0 >() ) && !noexcept( composite.format< 2 >() ) );
      static_assert( noexcept( composite.value< 2 >() ) && noexcept( composite.length< 2 >() ) );
      check( [ & ] { return composite.type< 2 >(); }, "type" );
      check( [ & ] { return composite.format< 2 >(); }, "format" );

      using absent = parameter_traits< std::optional< nested > >;
      static_assert( !noexcept( absent::type< 2 >() ) && !noexcept( absent::format< 2 >() ) );
      check( absent::type< 2 >, "type" );
      check( absent::format< 2 >, "format" );
      const tracked_parameter original{ std::make_shared< int >( 42 ) };
      tao::pq::parameter<> list( original );
      check( [ & ] { list.bind( std::optional< nested >{} ); }, "type" );
      TEST_ASSERT( list.size() == 1 && original.value.use_count() == 2 );
      check( [ & ] { list.reset( std::optional< nested >{} ); }, "type" );
      TEST_ASSERT( list.size() == 1 && original.value.use_count() == 2 );
      list.bind( 43 );
      TEST_ASSERT( list.size() == 2 );
   }
   {
      static_assert( noexcept( tao::pq::to_taopq( throwing_copy{} ) ) );
      const auto check = []( const auto& input ) {
         static_assert( !noexcept( tao::pq::to_taopq( input ) ) );
         tao::pq::parameter< 2 > params( 1 );
         try {
            params.bind( input );
            TEST_FAILED;
         }
         catch( const std::bad_alloc& ) {
            TEST_ASSERT( params.size() == 1 );
         }
      };
      throwing_copy value;
      check( member_reference{ value } );
      check( bound_reference{ value } );
   }
   {
      // libpq ignores lengths for SQL NULL and zero-terminated text.
      const char* const values[] = { nullptr, "text" };
      const int lengths[] = { -1, -1 };
      const int formats[] = { 1, 0 };
      tao::pq::internal::validate_parameter_lengths( 2, values, lengths, formats );
   }

   {
      constexpr auto max_length = static_cast< std::size_t >( std::numeric_limits< int >::max() );
      constexpr auto max_bytes = ( max_length - 2 ) / 2;
      static_assert( checked_bytea_length( 0 ) == 2 );
      static_assert( checked_bytea_length( max_bytes ) == max_length - 1 );
      for( const auto size : { max_bytes + 1, std::numeric_limits< std::size_t >::max() } ) {
         try {
            std::ignore = checked_bytea_length( size );
            TEST_FAILED;
         }
         catch( const std::length_error& ) {
         }
      }
      for( const auto size : { max_length + 1, std::numeric_limits< std::size_t >::max() } ) {
         try {
            std::ignore = checked_parameter_length( size );
            TEST_FAILED;
         }
         catch( const std::length_error& ) {
         }
      }
   }

   {
      const auto check_text = []< typename T >( const T& value ) {
         using traits = parameter_traits< T >;
         static_assert( traits::template type< 0 >() == tao::pq::oid::invalid );
         static_assert( traits::template length< 0 >() == 0 );
         static_assert( traits::template format< 0 >() == 0 );
         const traits t( value );
         TEST_ASSERT( t.template value< 0 >() != nullptr );
         TEST_ASSERT( std::string_view( t.template value< 0 >() ) == value );
      };
      check_text( std::string{} );
      check_text( std::string_view{} );
      check_text( std::string_view( "" ) );
      check_text( std::string_view( "1234suffix", 4 ) );

      static_assert( !parameter_traits< std::string >::self_contained );
      static_assert( parameter_traits< std::string_view >::self_contained );
      std::string source = "1234";
      const parameter_traits< std::string > borrowed( source );
      TEST_ASSERT( borrowed.value< 0 >() == source.c_str() );
      const parameter_traits< std::string_view > owned( source );
      source.front() = '9';
      TEST_ASSERT( owned.value< 0 >() == std::string_view( "1234" ) );
   }

   {
      const auto check_empty = []< typename T >( const T& value ) {
         const parameter_traits< T > traits( value );
         TEST_ASSERT( traits.template type< 0 >() == tao::pq::oid::bytea );
         TEST_ASSERT( traits.template value< 0 >() != nullptr );
         TEST_ASSERT( traits.template length< 0 >() == 0 );
         TEST_ASSERT( traits.template format< 0 >() == 0 );
         TEST_ASSERT( std::string_view( traits.template value< 0 >() ) == "\\x" );
         static_assert( parameter_traits< T >::self_contained );
      };
      check_empty( tao::pq::binary_view{} );
      check_empty( std::span< std::byte, 0 >{} );
      tao::pq::binary bytes;
      check_empty( bytes );
      bytes.reserve( 1 );
      check_empty( bytes );

      std::byte source[] = { std::byte{ 0 }, std::byte{ 0xff } };
      const parameter_traits< std::span< std::byte, 2 > > owned{ std::span( source ) };
      source[ 0 ] = std::byte{ 1 };
      TEST_ASSERT( std::string_view( owned.value< 0 >() ) == "\\x00ff" );
      std::string encoded = "prefix";
      owned.element< 0 >( encoded );
      owned.copy_to< 0 >( encoded );
      TEST_ASSERT( encoded == "prefix\\\\x00ff\\\\x00ff" );
   }

   {
      using mutable_traits = parameter_traits< char* >;
      using const_traits = parameter_traits< const char* >;
      static_assert( std::is_nothrow_constructible_v< mutable_traits, char* > );
      static_assert( std::is_nothrow_constructible_v< const_traits, const char* > );
      static_assert( !std::is_nothrow_constructible_v< const_traits, const char ( & )[ 4 ] > );
      static_assert( !std::constructible_from< const_traits, const char ( & )[] > );

      char buffer[ 8 ] = "abc";
      const mutable_traits borrowed( buffer );
      TEST_ASSERT( borrowed.value< 0 >() == buffer );
      char* data = buffer;
      TEST_ASSERT( mutable_traits( data ).value< 0 >() == data );
      const char incomplete[] = { 'a', 'b' };
      char unterminated[] = { 'x' };
      TEST_THROWS( const_traits( incomplete ) );
      TEST_THROWS( mutable_traits( unterminated ) );
      TEST_THROWS( const_traits( "abc\0def" ) );
      TEST_THROWS( const_traits( std::as_const( buffer ) ) );
   }

   {
      const char* pointer = nullptr;
      const parameter_traits< const char* > missing( pointer );
      TEST_ASSERT( missing.value< 0 >() == nullptr );
      std::string data;
      missing.element< 0 >( data );
      TEST_ASSERT( data == "NULL" );
      data.clear();
      missing.copy_to< 0 >( data );
      TEST_ASSERT( data == "\\N" );
   }

   TEST_ASSERT( parameter_traits< bool >( true ).value< 0 >() == std::string_view( "TRUE" ) );
   TEST_ASSERT( parameter_traits< signed char >( -42 ).value< 0 >() == std::string_view( "-42" ) );
   TEST_ASSERT( parameter_traits< unsigned char >( 255 ).value< 0 >() == std::string_view( "255" ) );

   {
      constexpr parameter_traits< char > letter( 'A' );
      static_assert( letter.columns == 1 );
      static_assert( letter.self_contained );
      static_assert( letter.type< 0 >() == tao::pq::oid::invalid );
      static_assert( letter.length< 0 >() == 0 );
      static_assert( letter.format< 0 >() == 0 );
      static_assert( std::string_view( letter.value< 0 >() ) == "A" );

      std::string data;
      parameter_traits< char >( '"' ).element< 0 >( data );
      constexpr std::string_view escaped_quote = R"("\"")";
      TEST_ASSERT( data == escaped_quote );
      data.clear();
      parameter_traits< char >( '\t' ).copy_to< 0 >( data );
      TEST_ASSERT( data == "\\\t" );
   }

   {
      const auto check_invalid_text = []< typename T >( const T& value ) {
         try {
            (void)parameter_traits< T >( value );
            TEST_FAILED;
         }
         catch( const std::invalid_argument& ) {
         }
      };
      check_invalid_text( '\0' );
      check_invalid_text( '\x80' );
      check_invalid_text( '\xff' );
      check_invalid_text( std::vector< char >{ '\xc3', '\xa9' } );
      check_invalid_text( std::string_view( "\0a", 2 ) );
      check_invalid_text( std::string( "a\0b", 3 ) );
      check_invalid_text( std::string_view( "a\0", 2 ) );
      check_invalid_text( std::optional< char >( '\0' ) );
      check_invalid_text( std::vector< std::string >{ "ok", std::string( "a\0b", 3 ) } );
   }

   {
      using tao::pq::oid;
      constexpr parameter_traits< oid > id( static_cast< oid >( 4294967295U ) );
      static_assert( id.columns == 1 && id.self_contained );
      static_assert( id.format< 0 >() == 0 && id.length< 0 >() == 0 );
      static_assert( std::string_view( id.value< 0 >() ) == "4294967295" );
      static_assert( parameter_traits< std::optional< oid > >::type< 0 >() == oid::oid );
   }

   {
      using tao::pq::oid;
      using ids = std::vector< oid >;
      static_assert( noexcept( parameter_traits< ids >::type< 0 >() ) );
      static_assert( parameter_traits< ids >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< ids >::format< 0 >() == 0 );
      static_assert( parameter_traits< std::optional< ids > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::vector< std::optional< oid > > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::array< ids, 2 > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::span< const oid > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::list< oid > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::set< oid > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::unordered_set< oid > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::vector< tao::pq::binary > >::type< 0 >() == oid::bytea_array );
      static_assert( parameter_traits< std::vector< tao::pq::binary_view > >::type< 0 >() == oid::bytea_array );

      using namespace std::chrono;
      static_assert( parameter_traits< std::vector< year_month_day > >::type< 0 >() == oid::date_array );
      static_assert( parameter_traits< std::vector< hh_mm_ss< seconds > > >::type< 0 >() == oid::time_array );
      static_assert( parameter_traits< std::vector< sys_seconds > >::type< 0 >() == oid::timestamptz_array );
      static_assert( parameter_traits< std::vector< local_seconds > >::type< 0 >() == oid::timestamp_array );
      static_assert( parameter_traits< std::vector< seconds > >::type< 0 >() == oid::interval_array );

      static_assert( parameter_traits< std::vector< int > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< bool > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< double > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::string > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< typed_number< oid::int4 > > >::type< 0 >() == oid::int4_array );
      using unknown = typed_number< static_cast< oid >( 123456 ) >;
      static_assert( parameter_traits< std::vector< unknown > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< throwing_metadata > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::tuple< oid > > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::vector< wrapped_oid > >::type< 0 >() == oid::oid_array );
      static_assert( parameter_traits< std::vector< std::tuple< int > > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::tuple< unknown > > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::tuple< throwing_metadata > > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::tuple< runtime_type > > >::type< 0 >() == oid::invalid );
   }

   {
      constexpr parameter_traits< int > number( -42 );
      static_assert( std::string_view( number.value< 0 >() ) == "-42" );
      std::string data;
      number.element< 0 >( data );
      data += ',';
      number.copy_to< 0 >( data );
      TEST_ASSERT( data == "-42,-42" );
   }

   {
      using input = std::optional< optional_value >;
      using traits = parameter_traits< input >;
      static_assert( std::is_nothrow_constructible_v< traits, const input& > );
      static_assert( !std::is_nothrow_constructible_v< traits, input&& > );
      TEST_ASSERT( traits( input{} ).value< 0 >() == nullptr );
      input v{ optional_value{ 42 } };
      TEST_ASSERT( traits( v ).value< 0 >() == std::string_view( "42" ) );
      TEST_ASSERT( v->number == 42 );
      TEST_ASSERT( traits( std::move( v ) ).value< 0 >() == std::string_view( "42" ) );
      TEST_ASSERT( v->number == 0 );
      TEST_THROWS( traits( input{ optional_value{ -1 } } ) );
   }

   {
      constexpr std::optional< int > value = 42;
      constexpr parameter_traits< std::optional< int > > present( value );
      constexpr parameter_traits< std::optional< int > > absent( std::nullopt );
      static_assert( std::string_view( present.value< 0 >() ) == "42" );
      static_assert( absent.value< 0 >() == nullptr );
   }

   try {
      std::ignore = tao::pq::parameter( invalid_length{} );
      TEST_FAILED;
   }
   catch( const std::length_error& ) {
   }

   const tracked_parameter p{ std::make_shared< int >( 42 ) };
   {
      tao::pq::parameter< 4 > params;
      TEST_ASSERT( params.empty() );
      TEST_ASSERT( params.size() == 0 );
      params.bind( p, std::pair( 1, 2 ) );
      TEST_ASSERT( !params.empty() );
      TEST_ASSERT( params.size() == 3 );
      params.bind();
      try {
         params.bind( throwing_parameter{}, 4 );
         TEST_FAILED;
      }
      catch( const std::length_error& ) {
         // Capacity is checked before any conversion.
      }
      TEST_ASSERT( params.size() == 3 );
      TEST_THROWS( params.bind( invalid_length{} ) );
      TEST_ASSERT( params.size() == 3 );
      TEST_THROWS( params.reset( p, throwing_parameter{} ) );
      TEST_ASSERT( params.size() == 3 );
      TEST_ASSERT( p.value.use_count() == 2 );
      params.reset( p );
      TEST_THROWS( params.bind( p, invalid_length{} ) );
      TEST_ASSERT( params.size() == 1 );
      TEST_ASSERT( p.value.use_count() == 2 );
      params.bind( params, params, 3 );
      TEST_ASSERT( params.size() == params.capacity() );
      TEST_THROWS( params.bind( params ) );
      TEST_THROWS( params.reset( params, 0 ) );
      TEST_ASSERT( params.size() == 4 );
      params.reset();
      TEST_ASSERT( params.empty() );
   }
   TEST_ASSERT( p.value.use_count() == 1 );

   TEST_THROWS( tao::pq::parameter< 1 >( p, 2 ) );
   TEST_ASSERT( p.value.use_count() == 1 );

   {
      tao::pq::parameter< 2 > params( p, p );
      TEST_ASSERT( p.value.use_count() == 3 );
      params.reset( p );
      TEST_ASSERT( p.value.use_count() == 2 );
      params.reset();
      TEST_ASSERT( p.value.use_count() == 1 );
      params.bind( p );
      TEST_ASSERT( p.value.use_count() == 2 );
   }
   TEST_ASSERT( p.value.use_count() == 1 );
   {
      tao::pq::parameter< 2 > combined;
      {
         tao::pq::parameter< 4 > source( p );
         auto copy = source;
         source.reset();
         TEST_ASSERT( p.value.use_count() == 2 );
         combined.bind( copy, std::as_const( copy ) );
      }
      TEST_ASSERT( p.value.use_count() == 2 );
      tao::pq::parameter< 2 > assigned( p );
      assigned = combined;
      TEST_ASSERT( p.value.use_count() == 2 );
      combined.reset();
      auto moved = std::move( assigned );
      TEST_ASSERT( assigned.empty() );
      TEST_ASSERT( moved.size() == 2 );
      assigned.reset( p, p );
      TEST_ASSERT( p.value.use_count() == 4 );
      assigned = std::move( moved );
      TEST_ASSERT( moved.empty() );
      TEST_ASSERT( assigned.size() == 2 );
      TEST_ASSERT( p.value.use_count() == 2 );
      assigned.reset();
      TEST_ASSERT( p.value.use_count() == 1 );
   }
   {
      const tao::pq::parameter< 4 > source( p, 2 );
      tao::pq::parameter< 1 > small;
      TEST_THROWS( tao::pq::parameter< 1 >( source ) );
      TEST_THROWS( ( small = source ) );
      TEST_THROWS( small.bind( source ) );
   }
   TEST_ASSERT( p.value.use_count() == 1 );
   return 0;
}
