// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace example
{
   template< bool Array, bool Copy >
   struct number
   {
      int value;
   };

   using sql_only = number< false, false >;
   using with_array = number< true, false >;
   using with_copy = number< false, true >;
   using both = number< true, true >;

   template< typename T >
   struct record
   {
      T value;
   };

   template< typename T >
   struct converted
   {
      T value;

      auto to_taopq() const -> T
      {
         return value;
      }
   };

   struct incomplete_copy
   {};

   struct invalid
   {};
}  // namespace example

template< typename T >
inline constexpr bool tao::pq::is_aggregate_parameter< example::record< T > > = true;

template< bool Array, bool Copy >
struct tao::pq::parameter_traits< example::number< Array, Copy > > final
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const example::number< Array, Copy > v )
      : tao::pq::parameter_traits< int >( v.value )
   {}

   parameter_traits( const parameter_traits& ) = delete;
   parameter_traits( parameter_traits&& ) = delete;

   template< std::size_t I >
      requires Array
   void element( std::string& data ) const&
   {
      data += value< I >();
   }

   // An rvalue overload alone does not provide array support.
   template< std::size_t I >
   void element( std::string& data ) &&
   {
      data += "17";
   }

   template< std::size_t I >
      requires Copy
   void copy_to( std::string& data ) const
   {
      data += value< I >();
   }
};

template<>
struct tao::pq::parameter_traits< example::incomplete_copy >
   : tao::pq::parameter_traits< std::pair< int, int > >
{
   explicit parameter_traits( example::incomplete_copy )
      : tao::pq::parameter_traits< std::pair< int, int > >( std::pair{ 1, 2 } )
   {}

   template< std::size_t I >
      requires( I == 0 )
   void copy_to( std::string& data ) const;
};

template<>
struct tao::pq::parameter_traits< example::invalid >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( example::invalid )
      : tao::pq::parameter_traits< int >( 1 )
   {}

   template< std::size_t I >
   void element( std::string& ) const = delete;

   template< std::size_t I >
   auto copy_to( std::string& ) const -> int;
};

namespace
{
   using namespace example;
   namespace pq = tao::pq;

   template< typename Writer, typename T >
   concept insertable = requires( Writer& w, const T& v ) { w.insert( v ); };

   template< typename T, bool Copy >
   consteval auto check_copy() -> bool
   {
      static_assert( pq::parameter_type_direct< const T& > );
      static_assert( insertable< pq::table_writer, T > == Copy );
      static_assert( insertable< pq::nonblocking_table_writer, T > == Copy );
      return true;
   }

   template< typename T, bool Array, bool Copy >
   consteval auto check_scalar() -> bool
   {
      static_assert( check_copy< T, Copy >() );
      static_assert( pq::parameter_type< std::vector< T > > == Array );
      static_assert( pq::parameter_type< std::vector< std::vector< T > > > == Array );
      static_assert( requires( const std::vector< T >& v ) { pq::as_array( v ); } == Array );
      if constexpr( Array ) {
         static_assert( check_copy< std::vector< T >, true >() );
      }
      return true;
   }

   template< bool Array, bool Copy >
   consteval auto check_number() -> bool
   {
      using T = number< Array, Copy >;
      static_assert( check_scalar< T, Array, Copy >() );
      static_assert( check_scalar< std::optional< T >, Array, Copy >() );
      static_assert( check_scalar< std::tuple< T >, Array, Copy >() );
      static_assert( check_scalar< converted< T >, Array, Copy >() );
      static_assert( check_scalar< record< T >, Array, Copy >() );
      static_assert( check_copy< std::tuple< int, std::pair< int, std::optional< T > > >, Copy >() );
      return true;
   }

   // COPY statement parameters use SQL serialization even when insert() is unavailable.
   static_assert( requires( const std::shared_ptr< pq::transaction >& tr, const sql_only& v ) {
      pq::table_writer( tr, "", v );
      pq::table_writer::start( tr, "", v );
   } );

   static_assert( check_number< false, false >() );
   static_assert( check_number< true, false >() );
   static_assert( check_number< false, true >() );
   static_assert( check_number< true, true >() );
   static_assert( check_scalar< invalid, false, false >() );
   static_assert( check_scalar< std::optional< invalid >, false, false >() );
   static_assert( check_scalar< converted< invalid >, false, false >() );
   static_assert( check_copy< incomplete_copy, false >() );
   static_assert( check_copy< converted< incomplete_copy >, false >() );
   static_assert( check_copy< std::optional< incomplete_copy >, false >() );
   static_assert( check_copy< std::pair< int, incomplete_copy >, false >() );

   void check_adapter_snapshots( pq::connection& c )
   {
      using text = converted< std::string >;
      static_assert( pq::parameter_traits< text >::self_contained );
      static_assert( !pq::parameter_traits< record< std::string > >::self_contained );

      pq::parameter< 3 > snapshot;
      {
         const converted< text > first{ text{ "short" } };
         const record< std::string > second{ "aggregate" };
         const auto last = std::optional{ text{ std::string( 4096, 'z' ) } };
         pq::parameter< 3 > source( first, second );
         source.bind( last );
         snapshot = source;
      }
      const auto moved = std::move( snapshot );
      TEST_ASSERT( snapshot.empty() );
      TEST_ASSERT( c.execute( "SELECT $1::text = 'short' AND $2::text = 'aggregate' AND $3::text = repeat('z', 4096)", moved ).as< bool >() );
   }

   void run()
   {
      const auto c = pq::connection::create( pq::internal::test_database() );
      check_adapter_snapshots( *c );
      const auto sql = "SELECT $1::int + $2::int + $3::int + $4::int";
      TEST_ASSERT( c->execute( sql, sql_only{ 1 }, with_array{ 2 }, with_copy{ 3 }, both{ 4 } ).as< int >() == 10 );
      const pq::parameter<> params( sql_only{ 1 }, with_array{ 2 }, with_copy{ 3 }, both{ 4 } );
      TEST_ASSERT( c->execute( sql, params ).as< int >() == 10 );
      TEST_ASSERT( c->execute( "SELECT $1::int + $2::int", incomplete_copy{} ).as< int >() == 3 );

      using chained = converted< converted< both > >;
      const chained number{ converted< both >{ both{ 42 } } };
      TEST_ASSERT( c->execute( "SELECT $1::int", number ).as< int >() == 42 );
      const pq::parameter<> bound( number );
      TEST_ASSERT( c->execute( "SELECT $1::int", bound ).as< int >() == 42 );

      using integers = std::vector< std::optional< int > >;
      TEST_ASSERT( c->execute( "SELECT $1::int[]", std::vector{ number } ).as< integers >() == integers{ 42 } );
      const std::vector< with_array > direct{ with_array{ 5 } };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", direct ).as< integers >() == integers{ 5 } );
      TEST_ASSERT( c->execute( "SELECT $1::int[]", pq::as_array( direct ) ).as< integers >() == integers{ 5 } );
      const std::vector< std::vector< with_array > > nested{ direct };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", nested ).as< std::vector< integers > >() == std::vector< integers >{ { 5 } } );

      const std::vector< std::optional< with_array > > values{ with_array{ 5 }, std::nullopt };
      const integers expected{ 5, std::nullopt };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", values ).as< integers >() == expected );
      TEST_ASSERT( c->execute( "SELECT $1::int[]", pq::as_array( values ) ).as< integers >() == expected );

      const std::vector< std::tuple< both > > wrapped{ std::tuple{ both{ 6 } } };
      TEST_ASSERT( c->execute( "SELECT $1::int[]", wrapped ).as< integers >() == integers{ 6 } );

      c->execute( "CREATE TEMP TABLE custom_fields ( a int, b int, c int[] )" );
      const auto copy = "COPY custom_fields FROM STDIN";
      const auto insert = []( auto& writer, const auto& array ) {
         const record< with_copy > first{ with_copy{ 1 } };
         const chained second{ converted< both >{ both{ 2 } } };
         writer.insert( std::pair{ first, std::optional{ second } }, array );
      };
      pq::table_writer blocking( c->direct(), copy );
      insert( blocking, values );
      insert( blocking, pq::as_array( values ) );
      TEST_ASSERT( blocking.commit() == 2 );

      auto writer = pq::table_writer::start( c->direct(), copy );
      pq::internal::complete_attempt( writer );
      insert( writer, values );
      pq::internal::complete_attempt( writer );
      insert( writer, pq::as_array( values ) );
      pq::internal::complete_attempt( writer );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      auto count = writer.try_commit();
      while( !count ) {
         pq::internal::wait_for_interest( writer.interest(), deadline );
         count = writer.try_commit();
      }
      TEST_ASSERT( *count == 2 );
      const auto rows = c->execute( "SELECT a, b, c FROM custom_fields" );
      rows.expect_rows( 4 );
      for( const auto& row : rows ) {
         TEST_ASSERT( row.tuple< int, int, integers >() == std::tuple{ 1, 2, expected } );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
