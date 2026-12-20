// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"

#include <array>
#include <list>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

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
static_assert( tao::pq::parameter_type< std::pair< std::string, tao::pq::binary > > );

// tuple
static_assert( !tao::pq::parameter_type< std::tuple<> > );
static_assert( tao::pq::parameter_type< std::tuple< int > > );
static_assert( tao::pq::parameter_type< std::tuple< bool, int, float > > );
static_assert( tao::pq::parameter_type< std::tuple< std::string, tao::pq::binary, unsigned > > );

// array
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

}  // namespace example

template<>
inline constexpr bool tao::pq::is_aggregate< example::user > = true;

static_assert( tao::pq::parameter_type< example::user > );
static_assert( !tao::pq::parameter_type< example::user2 > );  // not registered

namespace
{
   struct tracked_parameter
   {
      std::shared_ptr< int > value;
   };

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

auto main() -> int
{
   using tao::pq::parameter_traits;
   TEST_ASSERT( parameter_traits< bool >( true ).value< 0 >() == std::string_view( "TRUE" ) );
   TEST_ASSERT( parameter_traits< char >( 'A' ).value< 0 >() == std::string_view( "A" ) );
   TEST_ASSERT( parameter_traits< signed char >( -42 ).value< 0 >() == std::string_view( "-42" ) );
   TEST_ASSERT( parameter_traits< unsigned char >( 255 ).value< 0 >() == std::string_view( "255" ) );

   const tracked_parameter p{ std::make_shared< int >( 42 ) };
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
   return 0;
}
