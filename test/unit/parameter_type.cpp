// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/parameter_traits.hpp>

// Verify the native specialization before including the umbrella header.
static_assert( tao::pq::parameter_type_direct< tao::pq::oid > );
static_assert( tao::pq::parameter_traits< tao::pq::oid >::type< 0 >() == tao::pq::oid::oid );
static_assert( tao::pq::parameter_traits< Oid >::type< 0 >() == tao::pq::oid::invalid );

#include "utils/macros.hpp"
#include "utils/parameter_traits.hpp"
#include "utils/parameter_types.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq.hpp>
#include <tao/pq/internal/gen.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>

using example::const_input;
using example::optional_value;
using example::rvalue_only;
using example::throwing_metadata;
using tao::pq::test::all_calls;
using tao::pq::test::calls;
using tao::pq::test::check_argument;
using tao::pq::test::check_parameter_adapter;
using tao::pq::test::direct_calls;
using tao::pq::test::sql_only_calls;

using tao::pq::internal::checked_bytea_length;
using tao::pq::internal::checked_parameter_length;

static_assert( checked_parameter_length( 0 ) == 0 );
static_assert( checked_parameter_length( 1 ) == 1 );
static_assert( checked_parameter_length( std::numeric_limits< int >::max() ) == std::numeric_limits< int >::max() );

using empty_indices = tao::pq::internal::gen<>;
static_assert( std::same_as< empty_indices::outer_sequence, std::index_sequence<> > );
static_assert( std::same_as< empty_indices::inner_sequence, std::index_sequence<> > );

using mixed_indices = tao::pq::internal::gen< 0, 2, 0, 1, 3, 0 >;
static_assert( std::same_as< mixed_indices::outer_sequence, std::index_sequence< 1, 1, 3, 4, 4, 4 > > );
static_assert( std::same_as< mixed_indices::inner_sequence, std::index_sequence< 0, 1, 0, 0, 1, 2 > > );

template< std::size_t width >
struct wide_parameter
{};

template< std::size_t width >
struct tao::pq::parameter_traits< wide_parameter< width > >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const wide_parameter< width >& )
      : tao::pq::parameter_traits< int >( 0 )
   {}

   static constexpr std::size_t columns = width;
};

struct missing_value
{};

template<>
struct tao::pq::parameter_traits< missing_value >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( missing_value );
   static constexpr std::size_t columns = 3;

   template< std::size_t I >
      requires( I != 1 )
   auto value() const -> const char*;
};

struct wrong_length
{};

template<>
struct tao::pq::parameter_traits< wrong_length >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( wrong_length );
   static constexpr std::size_t columns = 2;

   template< std::size_t I >
   auto length() const -> std::conditional_t< I == 0, int, unsigned >;
};

struct runtime_columns
{};

template<>
struct tao::pq::parameter_traits< runtime_columns >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( runtime_columns );
   static const std::size_t columns;
};

struct runtime_ownership
{};

template<>
struct tao::pq::parameter_traits< runtime_ownership >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( runtime_ownership );
   static const bool self_contained;
};

struct reference_columns
{};

template<>
struct tao::pq::parameter_traits< reference_columns >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( reference_columns );
   static constexpr auto& columns = parameter_traits< int >::columns;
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

template< bool expected, typename S, typename... As >
consteval void check_statement_parameters()
{
   using namespace tao::pq;
   static_assert( requires( connection& c, const S& s ) {
      { c.execute( s, std::declval< As >()... ) } -> std::same_as< result >;
   } == expected );
   static_assert( requires( connection_pool& pool, const S& s ) {
      { pool.execute( s, std::declval< As >()... ) } -> std::same_as< result >;
   } == expected );
   static_assert( requires( transaction& tr, const S& s ) {
      { tr.execute( s, std::declval< As >()... ) } -> std::same_as< result >;
   } == expected );
   static_assert( requires( transaction& tr, const S& s ) { tr.send( s, std::declval< As >()... ); } == expected );
   static_assert( requires( pipeline& pl, const S& s ) { pl.send( s, std::declval< As >()... ); } == expected );
   using parent = const std::shared_ptr< transaction >&;
   static_assert( std::constructible_from< table_reader, parent, const S&, As... > == expected );
   static_assert( std::constructible_from< table_writer, parent, const S&, As... > == expected );
   static_assert( requires( parent tr, const S& s ) { table_reader::start( tr, s, std::declval< As >()... ); } == expected );
   static_assert( requires( parent tr, const S& s ) { table_writer::start( tr, s, std::declval< As >()... ); } == expected );
}

template< typename T, calls expected, std::size_t expected_columns = 1 >
consteval auto check_public_api() -> bool
{
   using namespace tao::pq;
   static_assert( check_argument< T, expected, expected_columns >() );
   check_statement_parameters< expected.direct, std::string, T >();
   // A dynamic list anywhere in the pack changes how all arguments are bound.
   check_statement_parameters< expected.bind, std::string, parameter<>&, T >();
   check_statement_parameters< expected.bind, std::string, T, parameter<>& >();
   static_assert( std::constructible_from< parameter<>, T > == expected.bind );
   static_assert( requires( parameter<>& p ) { p.reset( std::declval< T >() ); } == expected.bind );
   static_assert( requires( parameter<>& p ) { p.bind_placeholders( std::declval< T >() ); } == expected.bind );
   static_assert( requires( parameter<>& p ) { p.bind_placeholder( std::declval< T >() ); } == ( expected.bind && expected_columns == 1 ) );
   return true;
}

static_assert( check_public_api< const std::string&&, all_calls >() );
static_assert( check_public_api< const_input&, all_calls >() );
static_assert( check_public_api< const_input, calls{ .direct = false, .bind = true, .copy = false } >() );
static_assert( check_public_api< mutable_only&, direct_calls >() );
static_assert( check_public_api< std::optional< rvalue_only >&, calls{} >() );
static_assert( check_public_api< std::optional< rvalue_only >, direct_calls >() );
static_assert( check_public_api< const std::optional< example::mixed >&, sql_only_calls, 2 >() );
static_assert( check_public_api< const example::number< false, false >&, sql_only_calls >() );
static_assert( check_public_api< missing_value, calls{} >() );
static_assert( check_public_api< runtime_columns, calls{} >() );
static_assert( check_public_api< runtime_ownership, calls{} >() );
static_assert( check_argument< reference_columns, calls{} >() );
static_assert( check_argument< std::optional< runtime_columns >, calls{} >() );
static_assert( check_argument< std::pair< int, runtime_ownership >, calls{} >() );
static_assert( tao::pq::test::check_array< runtime_ownership, false >() );
static_assert( check_argument< wrong_length, calls{} >() );
static_assert( check_argument< std::optional< missing_value >, calls{} >() );
static_assert( check_argument< std::pair< int, wrong_length >, calls{} >() );

static_assert( check_argument< const std::tuple< mutable_only& >&, all_calls >() );
static_assert( check_argument< std::tuple< const mutable_only& >, calls{} >() );
static_assert( check_argument< rvalue_only&, calls{} >() );
static_assert( check_argument< rvalue_only, direct_calls >() );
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
static_assert( !range_argument< std::span< runtime_columns > > );
static_assert( !range_argument< std::span< runtime_ownership > > );
static_assert( !range_argument< std::vector< rvalue_only > > );
static_assert( !range_argument< std::vector< tao::pq::parameter<> > > );
static_assert( !range_argument< volatile std::string ( & )[ 2 ] > );

template< bool expected, typename S, typename... As >
consteval void check_parameter_count()
{
   check_statement_parameters< expected, S, const As&... >();
}

template< typename S >
consteval void check_parameter_limits()
{
   using excessive = wide_parameter< PQ_QUERY_PARAM_MAX_LIMIT + 1 >;
   using huge = wide_parameter< std::numeric_limits< std::size_t >::max() >;
   // Cross Clang's expression nesting limit and reuse one set of column checks.
   constexpr std::size_t block_width = ( PQ_QUERY_PARAM_MAX_LIMIT + 1 ) / 4;
   using block = wide_parameter< block_width >;
   static_assert( check_argument< block, all_calls, block_width >() );
   static_assert( check_argument< std::tuple< block, block, block, block >, calls{} >() );
   static_assert( check_public_api< excessive, calls{} >() );
   static_assert( check_argument< std::optional< excessive >, calls{} >() );
   static_assert( check_argument< example::record< excessive >, calls{} >() );
   static_assert( check_argument< example::converted< excessive >, calls{} >() );

   // Check the protocol boundary without instantiating 65,535 sets of accessors.
   using tao::pq::internal::valid_parameter_count;
   using wide = wide_parameter< PQ_QUERY_PARAM_MAX_LIMIT - 2 >;
   static_assert( valid_parameter_count< wide, std::pair< int, int > > );
   static_assert( !valid_parameter_count< wide, std::pair< int, int >, int > );
   static_assert( !valid_parameter_count< huge, int > );

   check_parameter_count< true, S >();
   check_parameter_count< false, S, block, block, block, block >();
   check_parameter_count< false, S, block, tao::pq::parameter< 1 >, block, block, block >();
   check_parameter_count< false, S, huge, int >();
   check_parameter_count< false, S, std::pair< huge, std::pair< int, int > > >();
   // A dynamic list can be partially filled, even when its capacity is the protocol limit.
   check_parameter_count< true, S, tao::pq::parameter< PQ_QUERY_PARAM_MAX_LIMIT >, int >();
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

static_assert( !tao::pq::parameter_type< wchar_t > );
static_assert( !tao::pq::parameter_type< char8_t > );
static_assert( !tao::pq::parameter_type< char16_t > );
static_assert( !tao::pq::parameter_type< char32_t > );

// optional
static_assert( tao::pq::parameter_type< std::optional< int > > );

// pair
static_assert( tao::pq::parameter_type< std::pair< bool, int > > );
static_assert( tao::pq::parameter_type< std::pair< int&, const std::string& > > );
static_assert( tao::pq::parameter_type< std::pair< std::string, tao::pq::binary > > );

// tuple
static_assert( tao::pq::parameter_type< std::tuple< int > > );
static_assert( tao::pq::parameter_type< std::tuple< int&, const std::string& > > );
static_assert( tao::pq::parameter_type< std::tuple< bool, int, float > > );
static_assert( tao::pq::parameter_type< std::tuple< std::string, tao::pq::binary, unsigned > > );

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

   struct invalid_aggregate
   {
      int id;
      user2 value;
   };
}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< example::invalid_aggregate > = true;

static_assert( std::copyable< tao::pq::parameter_traits< const_input > > );

static_assert( tao::pq::parameter_type< example::user > );
static_assert( !tao::pq::parameter_type< example::user2 > );  // not registered
static_assert( !tao::pq::parameter_type< std::optional< example::user2 > > );
static_assert( !tao::pq::parameter_type< std::pair< int, example::user2 > > );
static_assert( !tao::pq::parameter_type< std::tuple< example::user2 > > );
static_assert( !tao::pq::parameter_type< std::tuple< int, std::optional< example::user2 > > > );
static_assert( !tao::pq::parameter_type< std::vector< std::vector< example::user2 > > > );
static_assert( !tao::pq::parameter_type< std::pair< int, wide_parameter< 0 > > > );
static_assert( !tao::pq::parameter_type< std::tuple< wide_parameter< 0 > > > );
static_assert( !tao::pq::parameter_type< std::optional< tao::pq::parameter<> > > );
static_assert( !tao::pq::parameter_type< example::invalid_aggregate > );

namespace
{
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

   struct invalid_length
   {};

   struct throwing_serializer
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
struct tao::pq::parameter_traits< throwing_serializer >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( throwing_serializer )
      : tao::pq::parameter_traits< int >( 42 )
   {}

   template< std::size_t I >
   void element( std::string& ) const
   {
      throw std::invalid_argument( "element" );
   }

   template< std::size_t I >
   void copy_to( std::string& ) const
   {
      throw std::invalid_argument( "copy_to" );
   }
};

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

template< tao::pq::oid type_oid >
struct typed_number
{
   int value;
};

template< tao::pq::oid type_oid >
struct tao::pq::parameter_traits< typed_number< type_oid > > final
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const typed_number< type_oid >& input )
      : tao::pq::parameter_traits< int >( input.value )
   {}

   template< std::size_t I >
   [[nodiscard]] static constexpr auto type() noexcept -> tao::pq::oid
   {
      return type_oid;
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

namespace
{
   void check_composite_metadata()
   {
      using tao::pq::oid;
      using tao::pq::parameter_traits;
      using adapted = parameter_traits< wrapped_metadata >;
      static_assert( adapted::columns == 2 && adapted::self_contained );
      static_assert( adapted::format< 0 >() == 1 && adapted::type< 1 >() == oid::int4 );
      const wrapped_metadata metadata{ { oid::bytea }, { 1 } };
      const adapted converted( metadata );
      static_assert( noexcept( converted.type< 0 >() ) && !noexcept( converted.format< 1 >() ) );
      TEST_ASSERT( converted.type< 0 >() == oid::bytea && converted.format< 1 >() == 1 );
      TEST_ASSERT( converted.value< 0 >() == nullptr && converted.length< 1 >() == 0 );

      using input = std::pair< oid, std::tuple< runtime_type, runtime_format > >;
      using traits = parameter_traits< std::optional< input > >;
      static_assert( traits::type< 0 >() == oid::oid );
      static_assert( traits::format< 1 >() == 1 );
      static_assert( traits::type< 2 >() == oid::int4 );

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
   }

   template< std::size_t... Is >
   void check_wide_arguments( tao::pq::connection& c,
                              tao::pq::transaction& tr,
                              tao::pq::table_writer& writer,
                              tao::pq::nonblocking_table_writer& async_writer,
                              std::index_sequence< Is... > )
   {
      // Instantiate the call bodies with more than 256 separate arguments.
      const auto sql = "SELECT " + tao::pq::placeholders( sizeof...( Is ) );
      const tao::pq::parameter<> empty;
      c.execute( sql, Is... );
      tr.send( sql, Is..., empty );
      writer.insert( Is... );
      async_writer.insert( Is... );

      // A single tuple of the same width also expands its own element pack.
      using tuple = std::tuple< decltype( Is )... >;
      static_assert( check_argument< tuple&, all_calls, sizeof...( Is ) >() );
      static_assert( check_argument< tuple, all_calls, sizeof...( Is ) >() );

      static_assert( !requires( tao::pq::parameter< sizeof...( Is ) + 1 >& p ) { p.bind( Is..., missing_value{} ); } );
      static_assert( !requires { c.execute( sql, Is..., missing_value{} ); } );
      static_assert( !requires { tr.send( sql, Is..., rvalue_only{}, empty ); } );
      const example::number< false, false > sql_only{ 1 };
      static_assert( !requires { writer.insert( Is..., sql_only ); } );
      static_assert( !requires { async_writer.insert( Is..., sql_only ); } );
   }

   // Signatures alone cannot detect lost forwarding or a copy or move of
   // immovable traits during column expansion.
   [[maybe_unused]] void check_parameter_forwarding( tao::pq::connection& c,
                                                     tao::pq::transaction& tr,
                                                     tao::pq::connection_pool& pool,
                                                     const tao::pq::prepared& prepared,
                                                     tao::pq::table_writer& writer,
                                                     tao::pq::nonblocking_table_writer& async_writer )
   {
      using rvalue = std::optional< rvalue_only >;
      const auto sql = "SELECT $1::int, $2::int, $3::int, $4::int";
      const auto pair = std::pair( 2, 3 );
      c.execute( sql, optional_value{ 1 }, pair, rvalue{ std::in_place } );
      tr.execute( sql, optional_value{ 1 }, pair, rvalue{ std::in_place } );
      tr.send( sql, optional_value{ 1 }, pair, rvalue{ std::in_place } );
      tr.send( prepared, optional_value{ 1 }, pair, rvalue{ std::in_place } );
      pool.execute( sql, optional_value{ 1 }, pair, rvalue{ std::in_place } );

      // Check C++ argument forwarding only. PostgreSQL rejects placeholders in COPY.
      const auto parent = c.direct();
      const example::number< false, false > sql_only{ 1 };
      const auto copy_out = "COPY (SELECT $1::int, $2::int) TO STDOUT";
      const auto copy_in = "COPY t FROM STDIN WHERE id BETWEEN $1 AND $2";
      (void)tao::pq::table_reader( parent, copy_out, sql_only, rvalue{ std::in_place } );
      (void)tao::pq::table_reader::start( parent, copy_out, sql_only, rvalue{ std::in_place } );
      (void)tao::pq::table_writer( parent, copy_in, sql_only, rvalue{ std::in_place } );
      (void)tao::pq::table_writer::start( parent, copy_in, sql_only, rvalue{ std::in_place } );

      writer.insert( optional_value{ 1 }, pair, rvalue{ std::in_place } );
      async_writer.insert( optional_value{ 1 }, pair, rvalue{ std::in_place } );

      // Two arguments expand to 257 fields, exceeding Clang 16's default fold limit.
      writer.insert( wide_parameter< 256 >{}, 42 );
      async_writer.insert( wide_parameter< 256 >{}, 42 );
      check_wide_arguments( c, tr, writer, async_writer, std::make_index_sequence< 257 >() );

      // Mixing in a list must bind even a temporary through a const reference.
      const tao::pq::parameter<> params( optional_value{ 1 }, pair );
      tr.execute( sql, params, const_input{} );
      pool.execute( sql, const_input{}, params );
      tr.send( prepared, params, wide_parameter< 257 >{} );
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

namespace
{
   void check_trait_exceptions()
   {
      using tao::pq::parameter_traits;
      const auto check = []( const auto operation, const std::string_view expected ) {
         try {
            (void)operation();
            TEST_FAILED;
         }
         catch( const std::invalid_argument& e ) {
            TEST_ASSERT( e.what() == expected );
         }
      };

      using traits = parameter_traits< std::optional< throwing_metadata > >;
      static_assert( !noexcept( traits::type< 0 >() ) );
      static_assert( !noexcept( traits::format< 0 >() ) );
      static_assert( noexcept( parameter_traits< std::optional< int > >::type< 0 >() ) );
      static_assert( noexcept( parameter_traits< std::optional< int > >::format< 0 >() ) );
      check( traits::type< 0 >, "type" );
      check( traits::format< 0 >, "format" );

      using converted = parameter_traits< example::converted< throwing_metadata > >;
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

      std::string data;
      const auto check_serializers = [ & ]< typename T >( const T& input ) {
         const parameter_traits< T > wrapped( input );
         static_assert( !noexcept( wrapped.template element< 0 >( data ) ) );
         static_assert( !noexcept( wrapped.template copy_to< 0 >( data ) ) );
         check( [ & ] { wrapped.template element< 0 >( data ); }, "element" );
         check( [ & ] { wrapped.template copy_to< 0 >( data ); }, "copy_to" );
      };
      check_serializers( std::optional{ throwing_serializer{} } );
      check_serializers( std::tuple{ throwing_serializer{} } );
      check_serializers( example::record< throwing_serializer >{} );
      check_serializers( example::converted< throwing_serializer >{} );

      using pair = std::pair< int, throwing_serializer >;
      check( [ & ] { parameter_traits< pair >( pair{} ).copy_to< 1 >( data ); }, "copy_to" );
      using array = std::array< throwing_serializer, 1 >;
      const array values{};
      check( [ & ] { return tao::pq::as_array( values ); }, "element" );
      check( [ & ] { return parameter_traits< array >( values ); }, "element" );
   }

   void expect_capacity_error( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::length_error& ) {
      }
   }

   void check_wide_binding()
   {
      // Expand more than Clang 16's default fold limit in a single binding.
      constexpr std::size_t width = 257;
      using wide = wide_parameter< width >;
      tao::pq::parameter< 2 * width > params;
      params.bind( wide{} );
      TEST_ASSERT( params.size() == width );

      const std::array< wide, 2 > values{};
      expect_capacity_error( [ & ] { params.bind_range( values ); } );
      TEST_ASSERT( params.size() == width );
      params.reset();
      params.bind_range( values );
      TEST_ASSERT( params.size() == params.capacity() );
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

   {
      using namespace tao::pq::test;
      const std::array proxies{ conversion_proxy{ 42 } };
      check_owned_text< tao::pq::oid::invalid >( proxies, "{42}" );
      check_encoding( tao::pq::as_array( proxies ), std::array{ plain_text_column( "{42}" ) } );
   }
   check_composite_buffers();
   check_composite_metadata();
   check_trait_exceptions();
   check_wide_binding();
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
      using tao::pq::oid;
      static_assert( parameter_traits< std::vector< typed_number< oid::int4 > > >::type< 0 >() == oid::int4_array );
      using unknown = typed_number< static_cast< oid >( 123456 ) >;
      static_assert( parameter_traits< std::vector< unknown > >::type< 0 >() == oid::invalid );
      using number = typed_number< oid::int4 >;
      using bound = example::bound_reference< const number >;
      static_assert( check_parameter_adapter< bound >() );
      static_assert( std::same_as< parameter_traits< bound >::result_t, number > );
      static_assert( parameter_traits< std::optional< bound > >::type< 0 >() == oid::int4 );
      static_assert( parameter_traits< std::vector< bound > >::type< 0 >() == oid::int4_array );
      static_assert( parameter_traits< std::vector< std::tuple< unknown > > >::type< 0 >() == oid::invalid );
      static_assert( parameter_traits< std::vector< std::tuple< runtime_type > > >::type< 0 >() == oid::invalid );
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
      expect_capacity_error( [ & ] { small.bind( std::pair( 1, 2 ) ); } );
      TEST_ASSERT( small.empty() );
   }
   TEST_ASSERT( p.value.use_count() == 1 );
   return 0;
}
