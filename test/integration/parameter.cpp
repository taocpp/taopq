// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/parameter_types.hpp"
#include "utils/run.hpp"

#include <array>
#include <cstddef>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <optional>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

struct binding_probe
{};

template<>
struct tao::pq::parameter_traits< binding_probe >
   : tao::pq::parameter_traits< const char* >
{
   explicit parameter_traits( binding_probe& )
      : tao::pq::parameter_traits< const char* >( "T&" )
   {}

   explicit parameter_traits( const binding_probe& )
      : tao::pq::parameter_traits< const char* >( "const T&" )
   {}

   explicit parameter_traits( binding_probe&& )
      : tao::pq::parameter_traits< const char* >( "T&&" )
   {}
};

struct binding_record
{
   binding_probe stored;
   binding_probe& reference;
   const binding_probe& const_reference;
   mutable binding_probe writable;
};

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< binding_record > = true;

struct custom_binary
{
   int length = -1;
};

template<>
struct tao::pq::parameter_traits< custom_binary >
   : tao::pq::parameter_traits< tao::pq::binary_view >
{
   // Exercise the length-based copy for custom binary bindings.
   static constexpr bool self_contained = false;
   int size;

   explicit parameter_traits( const custom_binary v )
      : tao::pq::parameter_traits< tao::pq::binary_view >( tao::pq::to_binary_view( "a\0b", 3 ) ),
        size( v.length )
   {}

   template< std::size_t I >
   [[nodiscard]] static constexpr auto value() noexcept -> const char*
   {
      return "a\0b";
   }

   template< std::size_t I >
   [[nodiscard]] static constexpr auto format() noexcept -> int
   {
      return 1;
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto length() const noexcept -> int
   {
      return size;
   }
};

struct binary_proxy
{
   char* data;

   struct temporary
   {
      char* data;

      ~temporary()
      {
         // Make late copies observable without invalidating the buffer.
         if( data ) {
            data[ 0 ] = 'X';
         }
      }
   };

   operator temporary() const
   {
      return { data };
   }
};

template<>
struct tao::pq::parameter_traits< binary_proxy >
   : tao::pq::parameter_traits< custom_binary >
{
   const char* data;

   explicit parameter_traits( const binary_proxy::temporary& v )
      : tao::pq::parameter_traits< custom_binary >( custom_binary{ 3 } ),
        data( v.data )
   {}

   template< std::size_t I >
   [[nodiscard]] auto value() const noexcept -> const char*
   {
      return data;
   }
};

struct owned_binary_proxy : binary_proxy
{};

template<>
struct tao::pq::parameter_traits< owned_binary_proxy >
   : tao::pq::parameter_traits< tao::pq::binary_view >
{
   explicit parameter_traits( const binary_proxy::temporary& v )
      : tao::pq::parameter_traits< tao::pq::binary_view >( tao::pq::to_binary_view( v.data, 3 ) )
   {}
};

namespace
{
   struct record
   {
      std::string name;
      int age;

      [[nodiscard]] auto to_taopq() const noexcept
      {
         return std::tie( name, age );
      }
   };

   static_assert( !tao::pq::parameter_traits< record >::self_contained );

   using example::throwing_parameter;

   void check_expansion( tao::pq::connection& c )
   {
      using row = std::tuple< int, std::optional< int >, std::optional< int >, std::string, std::string >;
      const auto sql = "SELECT $1::int, $2::int, $3::int, $4::text, encode($5::bytea, 'hex')";
      const auto prepared = c.prepare( "mixed_widths", sql );
      const auto check = [ & ]( const auto& statement ) {
         const auto bytes = tao::pq::to_binary_view( "a\0b", 3 );
         std::optional< std::pair< int, int > > middle( std::in_place, 2, 3 );
         const row expected( 1, 2, 3, "four", "610062" );
         TEST_ASSERT( c.execute( statement, 1, middle, "four", bytes ).template as< row >() == expected );
         const tao::pq::parameter prefix( 1 );
         TEST_ASSERT( c.execute( statement, prefix, middle, "four", bytes ).template as< row >() == expected );
         middle.reset();
         const auto absent = c.execute( statement, 1, middle, "four", bytes );
         TEST_ASSERT( absent.template as< row >() == row( 1, std::nullopt, std::nullopt, "four", "610062" ) );
      };
      check( sql );
      check( prepared );
   }

   void check_composite( tao::pq::connection& c )
   {
      using row = std::tuple< int, std::string, std::optional< int >, std::optional< int >, std::string >;
      const auto sql = "SELECT $1::int, $2::text, $3::int, $4::int, encode($5::bytea, 'hex')";
      const auto prepared = c.prepare( "composite", sql );
      auto input = std::tuple( std::pair( 1, std::string( "before" ) ), std::optional( std::pair( 3, 4 ) ), tao::pq::to_binary( "a\0b", 3 ) );
      const row before( 1, "before", 3, 4, "610062" );
      TEST_ASSERT( c.execute( sql, input ).as< row >() == before );

      const tao::pq::parameter snapshot( input );
      std::get< 0 >( input ).second = "a\tb\nc\\";
      std::get< 1 >( input ).reset();
      const row after( 1, "a\tb\nc\\", std::nullopt, std::nullopt, "610062" );
      TEST_ASSERT( c.execute( prepared, snapshot ).as< row >() == before );
      TEST_ASSERT( c.execute( prepared, input ).as< row >() == after );

      c.execute( "CREATE TEMP TABLE composite_copy (a integer, b text, c integer, d integer, e bytea)" );
      tao::pq::table_writer writer( c.direct(), "COPY composite_copy FROM STDIN" );
      writer.insert( input );
      TEST_ASSERT( writer.commit() == 1 );
      TEST_ASSERT( c.execute( "SELECT a, b, c, d, encode(e, 'hex') FROM composite_copy" ).as< row >() == after );
   }

   void check_binding_access( tao::pq::connection& c )
   {
      using signatures = std::vector< std::string >;
      tao::pq::parameter params;
      const auto check = [ & ]( const signatures& expected ) {
         TEST_ASSERT( c.execute( "SELECT ARRAY[" + params.placeholders() + "]::text[]", params ).as< signatures >() == expected );
      };

      binding_probe x;
      params.bind( x );
      params.bind( std::as_const( x ) );
      params.bind( std::tuple{ x } );
      params.bind( std::tie( x ) );
      params.bind( std::tie( std::as_const( x ) ) );
      check( { "T&", "const T&", "T&&", "T&", "const T&" } );

      const binding_record record{ x, x, x, x };
      params.reset( record );
      check( { "const T&", "T&", "const T&", "T&" } );

      const std::pair< binding_probe&, const binding_probe& > refs{ x, x };
      params.reset( refs );
      std::array values{ x };
      params.bind_range( std::move( values ) );
      params.bind_range( std::as_const( values ) );
      params.bind_range( values | std::views::transform( []( binding_probe ) { return binding_probe{}; } ) );
      params.bind_range( std::array{ std::tie( x ) } );
      check( { "T&", "const T&", "T&", "const T&", "T&&", "T&" } );

      params.reset();
      const auto sql = "SELECT ARRAY[$1::text, $2::text, $3::text]";
      const signatures expected{ "T&", "const T&", "T&&" };
      TEST_ASSERT( c.execute( sql, x, std::as_const( x ), binding_probe{} ).as< signatures >() == expected );
      TEST_ASSERT( c.execute( sql, x, params, std::as_const( x ), binding_probe{} ).as< signatures >() == expected );
      TEST_ASSERT( params.bind_placeholder( std::as_const( x ) ) == "$1" );
      TEST_ASSERT( c.execute( sql, x, params, binding_probe{} ).as< signatures >() == expected );

      // Rolling back the list cannot undo a move made by an earlier conversion.
      std::optional value{ example::optional_value{ 42 } };
      tao::pq::internal::expect< std::invalid_argument >( [ & ] { (void)params.bind_placeholders( std::move( value ), example::optional_value{ -1 } ); } );
      TEST_ASSERT( value->number == 0 );
      check( { "const T&" } );

      // Mixed submission converts left to right and stops at the first failure.
      example::optional_value first{ 1 };
      example::optional_value last{ 2 };
      tao::pq::internal::expect< std::invalid_argument >( [ & ] { c.execute( "SELECT 1", std::move( first ), params, example::optional_value{ -1 }, std::move( last ) ); } );
      TEST_ASSERT( ( first.number == 0 ) && ( last.number == 2 ) );
   }

   void check_snapshots( tao::pq::connection& c )
   {
      char buffer[] = "row-0";
      tao::pq::parameter rows;
      for( const char digit : { '1', '2', '3' } ) {
         buffer[ 4 ] = digit;
         rows.bind( buffer );
      }
      buffer[ 4 ] = 'x';
      const std::vector< std::string > expected{ "row-1", "row-2", "row-3", "row-x" };
      TEST_ASSERT( c.execute( "SELECT ARRAY[$1, $2, $3, $4]::text[]", rows, buffer ).as< std::vector< std::string > >() == expected );

      const auto sql = "SELECT $1::int * 100 + $2::int * 10 + $3::int";
      tao::pq::parameter source( 1 );
      tao::pq::parameter result;
      result.bind( source, 2, std::move( source ) );
      TEST_ASSERT( source.size() == 1 );
      source.reset( 3 );
      TEST_ASSERT( c.execute( sql, result ).as< int >() == 121 );
      result.reset( 2, source, source );
      source.reset( 4 );
      TEST_ASSERT( c.execute( sql, source, 2, std::as_const( source ) ).as< int >() == 424 );

      source.reset( std::move( result ) );
      TEST_ASSERT( c.execute( sql, source ).as< int >() == 233 );
      const tao::pq::parameter empty;
      result.bind( empty );
      TEST_ASSERT( result.bind_placeholders( empty, empty ).empty() );
      TEST_ASSERT( c.execute( sql, result ).as< int >() == 233 );
      result.reset( empty );
      TEST_ASSERT( result.empty() );

      tao::pq::parameter list;
      list.bind( empty, 1, list );
      TEST_ASSERT( empty.empty() && ( list.size() == 1 ) );
      const tao::pq::parameter copy( list );
      const tao::pq::parameter combined( std::move( list ), 2, copy );
      TEST_ASSERT( list.size() == 1 );
      TEST_ASSERT( c.execute( sql, combined ).as< int >() == 121 );
      list.bind( 2, std::as_const( list ), std::move( list ) );
      TEST_ASSERT( c.execute( "SELECT ARRAY[$1, $2, $3, $4]::int[] = ARRAY[1, 2, 1, 1]", list ).as< bool >() );
      TEST_ASSERT( c.execute( "SELECT $1::int", copy ).as< int >() == 1 );
   }

   struct counting_resource final : std::pmr::memory_resource
   {
      std::size_t allocations = 0;
      std::size_t deallocations = 0;

      [[nodiscard]] auto do_allocate( const std::size_t bytes, const std::size_t alignment ) -> void* override
      {
         auto* p = std::pmr::new_delete_resource()->allocate( bytes, alignment );
         ++allocations;
         return p;
      }

      void do_deallocate( void* p, const std::size_t bytes, const std::size_t alignment ) override
      {
         std::pmr::new_delete_resource()->deallocate( p, bytes, alignment );
         ++deallocations;
      }

      [[nodiscard]] auto do_is_equal( const std::pmr::memory_resource& other ) const noexcept -> bool override
      {
         return this == &other;
      }
   };

   void check_allocator_lifetime( tao::pq::connection& c )
   {
      struct message
      {
         mutable counting_resource resource;

         [[nodiscard]] auto to_taopq() const
         {
            return std::pmr::vector< std::byte >( 3, std::byte{ 0xab }, &resource );
         }
      };

      tao::pq::parameter copy;
      {
         const message input;
         tao::pq::parameter params( input );
         // Check before destroying the resource so a retained vector fails deterministically.
         TEST_ASSERT( input.resource.allocations > 0 );
         TEST_ASSERT( input.resource.deallocations == input.resource.allocations );

         const auto before = input.resource.allocations;
         tao::pq::internal::expect< std::invalid_argument >( [ & ] { params.reset( 42, input, throwing_parameter{} ); } );
         TEST_ASSERT( input.resource.allocations > before );
         TEST_ASSERT( input.resource.deallocations == input.resource.allocations );
         copy = params;
      }
      TEST_ASSERT( c.execute( "SELECT $1", copy ).as< tao::pq::binary >() == tao::pq::binary( 3, std::byte{ 0xab } ) );
   }

   void check_conversion_lifetime( tao::pq::connection& c )
   {
      char first[] = "a\0b";
      char second[] = "c\0d";
      tao::pq::parameter params;
      params.bind( binary_proxy{ first } );
      params.bind_range( std::array{ binary_proxy{ second }, binary_proxy{ nullptr } } );
      TEST_ASSERT( ( first[ 0 ] == 'X' ) && ( second[ 0 ] == 'X' ) );
      const auto sql = "SELECT encode($1, 'hex') = '610062' AND encode($2, 'hex') = '630064' AND $3 IS NULL";
      TEST_ASSERT( c.execute( sql, params ).as< bool >() );

      char replacement[] = "e\0f";
      TEST_THROWS( params.reset( binary_proxy{ replacement }, throwing_parameter{} ) );
      TEST_ASSERT( replacement[ 0 ] == 'X' );
      TEST_ASSERT( c.execute( sql, params ).as< bool >() );
      replacement[ 0 ] = 'e';
      params.reset( binary_proxy{ replacement } );
      TEST_ASSERT( c.execute( "SELECT encode($1, 'hex')", params ).as< std::string >() == "650066" );

      // Direct submission must read the bytes before the conversion temporary expires.
      char direct[] = "a\0b";
      char mixed[] = "g\0h";
      const auto id = c.prepare( "mixed_binary", "SELECT encode($1::bytea || $2::bytea || $3::bytea, 'hex')" );
      bool borrowed = false;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query_prepared.before = [ & ]( const auto&, const char*, const int count, const char* const* values, const int*, const int* ) {
         borrowed = ( count == 3 ) && ( values[ 1 ] == mixed ) && ( mixed[ 0 ] == 'g' );
      };
      c.set_log_handler( log );
      const auto pipeline = c.pipeline();
      pipeline->send( "SELECT encode($1::bytea, 'hex')", binary_proxy{ direct } );
      TEST_ASSERT( direct[ 0 ] == 'X' );
      tao::pq::internal::expect< std::invalid_argument >( [ & ] { pipeline->send( "SELECT $1::int", throwing_parameter{} ); } );

      // The mixed send borrows the proxy's bytes through the libpq call.
      pipeline->send( id, params, binary_proxy{ mixed }, std::move( params ) );
      TEST_ASSERT( borrowed );
      TEST_ASSERT( ( mixed[ 0 ] == 'X' ) && ( params.size() == 1 ) );
      params.reset();
      pipeline->sync();
      TEST_ASSERT( pipeline->get_result().as< std::string >() == "610062" );
      TEST_ASSERT( pipeline->get_result().as< std::string >() == "650066670068650066" );
      pipeline->consume_sync();
      pipeline->finish();
      c.reset_log_handler();

      // Nested traits must own the encoding before their constructor returns.
      char nested[] = "g\0h";
      params.reset( std::tuple{ std::optional{ owned_binary_proxy{ { nested } } } } );
      TEST_ASSERT( nested[ 0 ] == 'X' );
      TEST_ASSERT( c.execute( "SELECT encode($1, 'hex')", params ).as< std::string >() == "670068" );
   }

   template< std::size_t... Is >
   void check_wide_binding( tao::pq::connection& c, std::index_sequence< Is... > )
   {
      tao::pq::parameter params( -1 );
      const auto sql = "SELECT ARRAY[$1, " + params.bind_placeholders( Is... ) + "]::int[]";
      const std::vector< int > expected{ -1, static_cast< int >( Is )... };
      TEST_ASSERT( c.execute( sql, params ).template as< std::vector< int > >() == expected );
   }

   void check_range_binding( tao::pq::connection& c )
   {
      namespace pq = tao::pq;
      pq::parameter params( 10 );
      const auto original = params;
      params.bind_range( std::vector< record >{ { "Alice", 21 }, { "Bob", 32 } } );
      TEST_ASSERT( params.placeholders() == "$1, $2, $3, $4, $5" );
      const auto users = c.execute( "SELECT $1::int, $2::text, $3::int, $4::text, $5::int", params );
      TEST_ASSERT( users.as< std::tuple< int, std::string, int, std::string, int > >() == std::tuple( 10, "Alice", 21, "Bob", 32 ) );
      TEST_ASSERT( c.execute( "SELECT $1::int", original ).as< int >() == 10 );

      params.reset();
      params.bind_range( std::vector< bool >{ true, false } );
      params.bind_range( std::array< std::optional< pq::oid >, 2 >{ pq::oid::int4, std::nullopt } );
      const auto typed = c.execute( "SELECT $1::bool, $2::bool, $3, $4", params );
      TEST_ASSERT( ( typed.type( 2 ) == pq::oid::oid ) && ( typed.type( 3 ) == pq::oid::oid ) );
      TEST_ASSERT( typed.as< std::tuple< bool, bool, pq::oid, std::optional< pq::oid > > >() == std::tuple( true, false, pq::oid::int4, std::nullopt ) );

      params.reset();
      char names[ 2 ][ 8 ]{ "one", "two" };
      params.bind_range( std::span( names ) );
      names[ 0 ][ 0 ] = 'X';
      TEST_THROWS( params.bind_range( std::as_const( names ) ) );
      TEST_THROWS( params.bind_range( std::array{ custom_binary{ 3 }, custom_binary{ -1 } } ) );
      TEST_ASSERT( params.size() == 2 );
      params.bind_range( std::array{ custom_binary{ 3 } } );
      TEST_ASSERT( c.execute( "SELECT $1::text || $2::text || encode($3::bytea, 'hex')", params ).as< std::string >() == "onetwo610062" );

      params.reset();
      std::istringstream input( "1 2 3" );
      params.bind_range( std::views::istream< int >( input ) );
      const auto rows = c.execute( "VALUES (4), (5) ORDER BY 1" );
      params.bind_range( rows.iter< int >() );
      TEST_ASSERT( c.execute( "SELECT ARRAY[" + params.placeholders() + "]::int[]", params ).as< std::vector< int > >() == std::vector{ 1, 2, 3, 4, 5 } );

      const std::array ids{ 10, 20 };
      params.reset( ids );
      params.bind_range( ids );
      TEST_ASSERT( c.execute( "SELECT $1::int[] = ARRAY[$2::int, $3::int]", params ).as< bool >() );

      params.reset();
      std::vector< std::string > words{ std::string( 256, 'a' ), "b" };
      params.bind_range( std::move( words ) );
      TEST_ASSERT( ( words[ 0 ].size() == 256 ) && ( words[ 1 ] == "b" ) );
      params.bind_range( words | std::views::transform( []( auto& word ) -> std::string&& { return std::move( word ); } ) );
      words.clear();
      TEST_ASSERT( c.execute( "SELECT length($1::text || $2::text) = 257 AND $1 = $3 AND $2 = $4", params ).as< bool >() );
   }

   void check_placeholders( tao::pq::connection& c )
   {
      namespace pq = tao::pq;
      pq::parameter params;
      const auto name = params.bind_placeholder( std::string( "O'Reilly" ) );
      const auto age = params.bind_placeholder( 42 );
      const auto sql = "SELECT " + name + "::text || ' ' || " + age + "::text || ' ' || " + name;
      TEST_ASSERT( c.execute( sql, params ).as< std::string >() == "O'Reilly 42 O'Reilly" );

      c.execute( "CREATE TEMP TABLE placeholder_users (name text, age integer)" );
      params.reset();
      std::string insert = "INSERT INTO placeholder_users VALUES ";
      for( const auto& user : { record{ "Alice", 21 }, record{ "Bob", 22 } } ) {
         if( !params.empty() ) {
            insert += ", ";
         }
         insert += "(" + params.bind_placeholders( user ) + ")";
      }
      TEST_ASSERT( insert == "INSERT INTO placeholder_users VALUES ($1, $2), ($3, $4)" );
      c.execute( insert, params );
      TEST_ASSERT( c.execute( "SELECT string_agg(name || age, ',' ORDER BY age) FROM placeholder_users" ).as< std::string >() == "Alice21,Bob22" );

      const auto id = c.prepare( "placeholder_sum", "SELECT " + pq::placeholder( 1 ) + "::int + " + pq::placeholder( 2 ) + "::int" );
      params.reset( 21 );
      TEST_ASSERT( params.bind_placeholders( params ) == "$2" );
      TEST_ASSERT( c.execute( id, params ).as< int >() == 42 );

      params.reset();
      const std::optional< std::pair< int, int > > present( std::in_place, 1, 2 );
      const std::optional< std::tuple< int, int > > absent;
      TEST_ASSERT( params.bind_placeholders( present, absent ) == "$1, $2, $3, $4" );
      TEST_ASSERT( c.execute( "SELECT ARRAY[" + params.placeholders() + "]::int[] = ARRAY[1,2,NULL,NULL]", params ).as< bool >() );

      pq::parameter source( 1 );
      params.reset();
      TEST_ASSERT( params.bind_placeholders( source, 2, source ) == "$1, $2, $3" );
      TEST_ASSERT( c.execute( "SELECT ARRAY[" + params.placeholders() + "]::int[] = ARRAY[1,2,1]", params ).as< bool >() );

      source.reset( 42 );
      try {
         (void)source.bind_placeholder( throwing_parameter{} );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
         TEST_ASSERT( source.size() == 1 );
      }
      TEST_ASSERT( source.bind_placeholder( 0 ) == "$2" );
      TEST_ASSERT( c.execute( id, source ).as< int >() == 42 );
   }

   void check_send_callbacks( tao::pq::connection& c )
   {
      const auto sql = "SELECT $1::text";
      const auto id = c.prepare( "parameter_snapshot", sql );
      const std::string original( 4096, 'a' );
      tao::pq::parameter params( original );
      tao::pq::parameter saved;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = [ & ]( const auto&... ) { saved = params; };
      c.set_log_handler( log );
      TEST_ASSERT( c.execute( sql, std::move( params ) ).as< std::string >() == original );
      c.reset_log_handler();
      TEST_ASSERT( params.size() == 1 );
      params.reset( "changed" );
      TEST_ASSERT( c.execute( id, saved ).as< std::string >() == original );

      const auto pipeline = c.pipeline();
      pipeline->send( id, saved );
      saved.reset();
      pipeline->sync();
      TEST_ASSERT( pipeline->get_result().as< std::string >() == original );
      pipeline->consume_sync();
      pipeline->finish();

      tao::pq::table_reader reader( c.direct(), "COPY (SELECT 42) TO STDOUT", saved );
      TEST_ASSERT( reader.get_row() && ( reader.row().as< int >() == 42 ) );
      TEST_ASSERT( !reader.get_row() );
   }

   void check_pool_parameters( const std::string& info )
   {
      namespace pq = tao::pq;
      pq::parameter params( 4 );
      const auto pool = pq::connection_pool::create( info, { .initialize = [ & ]( auto& ) { TEST_ASSERT( params.size() == 1 ); }, .max_connections = 1 } );
      const auto log = std::make_shared< pq::log >();
      log->connection_pool.borrow = [ & ]( const auto&, const auto& ) { TEST_ASSERT( params.size() == 1 ); };
      pool->set_log_handler( log );
      const auto sql = "SELECT $1::int";
      TEST_ASSERT( pool->execute( sql, std::move( params ) ).as< int >() == 4 );
      TEST_ASSERT( params.size() == 1 );
      TEST_ASSERT( pool->execute( "SELECT $1::int * 100 + $2::int * 10 + $3::int", params, 2, std::as_const( params ) ).as< int >() == 424 );

      // A failed checkout must precede argument conversion.
      const auto checkout = pool->connection();
      try {
         pool->execute( sql, params, throwing_parameter{} );
         TEST_FAILED;
      }
      catch( const pq::pool_exhausted& ) {
         TEST_ASSERT( checkout->is_open() );
      }
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();

      const auto conn = tao::pq::connection::create( connection_string );
      check_expansion( *conn );
      check_composite( *conn );
      check_binding_access( *conn );
      check_snapshots( *conn );
      check_conversion_lifetime( *conn );
      check_allocator_lifetime( *conn );
      check_wide_binding( *conn, std::make_index_sequence< 32 >() );
      check_range_binding( *conn );
      check_placeholders( *conn );
      check_send_callbacks( *conn );
      check_pool_parameters( connection_string );

      {
         tao::pq::parameter params( 41 );
         TEST_ASSERT( conn->execute( "SELECT $1::int + $2::int", params, 1 ).as< int >() == 42 );
         while( params.size() <= ( params.max_size() / 2 ) ) {
            params.bind( params );
         }
         tao::pq::internal::expect< std::length_error >( [ & ] { conn->execute( "SELECT 1", params, params ); } );
         // The complete count must be checked before the first conversion.
         tao::pq::internal::expect< std::length_error >( [ & ] { conn->execute( "SELECT 1", throwing_parameter{}, params, params ); } );
      }

      {
         const auto raw = conn->prepare( "custom_binary", "SELECT encode($1::bytea, 'hex')" );
         TEST_ASSERT( conn->execute( raw, custom_binary{ 3 } ).as< std::string >() == "610062" );
         TEST_ASSERT( conn->execute( raw, tao::pq::parameter( custom_binary{ 3 } ) ).as< std::string >() == "610062" );

         const auto sql = "SELECT $1::int, $2::text";
         const auto check_lengths = conn->prepare( "check_lengths", sql );
         const auto tr = conn->transaction();
         const auto check = [ & ]( const auto& statement, const auto& first ) {
            try {
               tr->execute( statement, first, custom_binary{} );
               TEST_FAILED;
            }
            catch( const std::length_error& e ) {
               TEST_ASSERT( std::string_view( e.what() ).contains( "$2 has negative length -1" ) );
            }
         };
         tao::pq::parameter params( 42 );
         check( sql, 1 );
         check( check_lengths, 1 );
         check( sql, params );
         check( check_lengths, params );

         TEST_THROWS( params.bind( 1, custom_binary{} ) );
         TEST_THROWS( params.reset( 2, custom_binary{} ) );
         TEST_ASSERT( params.size() == 1 );
         TEST_ASSERT( tr->execute( "SELECT $1::int", params ).as< int >() == 42 );
         tr->commit();
      }

      {
         tao::pq::parameter params( std::string( "a" ) );
         params.bind( params );
         params.reset( params );
         auto& alias = params;
         params = alias;
         params = std::move( alias );
         TEST_ASSERT( conn->execute( "SELECT $1 || $2", params ).as< std::string >() == "aa" );

         const auto check_conversion = []( const auto& operation ) {
            try {
               operation();
               TEST_FAILED;
            }
            catch( const std::invalid_argument& e ) {
               TEST_ASSERT( std::string_view( e.what() ) == "conversion failed" );
            }
         };
         TEST_ASSERT( conn->execute( "SELECT $1::int", throwing_parameter{ .fail = false } ).as< int >() == 42 );
         check_conversion( [ & ] { conn->execute( "SELECT $1::int", throwing_parameter{} ); } );
         check_conversion( [ & ] { conn->execute( "SELECT 1", params, 3, throwing_parameter{} ); } );
         // A rejected first submission leaves no command to synchronize.
         const auto pipeline = conn->pipeline();
         check_conversion( [ & ] { pipeline->send( "SELECT $1, $2, $3", params, throwing_parameter{} ); } );
         pipeline->finish();
         check_conversion( [ & ] { params.bind( 3, throwing_parameter{} ); } );
         check_conversion( [ & ] { (void)params.bind_placeholders( 3, throwing_parameter{} ); } );
         check_conversion( [ & ] { params.reset( std::string( "b" ), throwing_parameter{} ); } );
         TEST_ASSERT( conn->execute( "SELECT $1 || $2", params ).as< std::string >() == "aa" );
         params.reset( 1, params, params );
         TEST_ASSERT( conn->execute( "SELECT $1::int = 1 AND $2 || $3 || $4 || $5 = 'aaaa'", params ).as< bool >() );
      }

      {
         std::string text = "Morgan";
         const char* c_string = text.c_str();
         const tao::pq::parameter params( text, c_string, std::string_view( text ).substr( 1, 3 ) );
         text[ 0 ] = 'X';
         text[ 1 ] = 'Y';
         const auto sql = "SELECT $1 = 'Morgan' AND $2::text = 'Morgan' AND $3 = 'org'";
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
         text.assign( 4096, 'z' );
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
      }

      {
         tao::pq::parameter copy;
         {
            record user{ std::string( 4096, 'a' ), 42 };
            auto bytes = tao::pq::to_binary( std::string( "a\0b", 3 ) );
            tao::pq::parameter source;
            source.bind( user, bytes, tao::pq::to_binary_view( bytes ) );
            source.bind( std::pair( std::optional< std::string_view >( user.name ), std::optional< std::string >() ) );
            user.name.assign( 4096, 'b' );
            bytes.front() = std::byte{ 0 };
            copy = source;
         }
         const auto sql = "SELECT $1 = repeat('a', 4096) AND $2::int = 42 AND encode($3, 'hex') = '610062' "
                          "AND $4 = $3 AND $5 = $1 AND $6::text IS NULL";
         TEST_ASSERT( conn->execute( sql, copy ).as< bool >() );
      }

      {
         const std::string empty;
         const char* missing = nullptr;
         const tao::pq::parameter params( std::string_view{}, std::string_view( empty ), tao::pq::binary_view{}, tao::pq::to_binary_view( empty ), missing, "" );
         const auto sql = "SELECT $1 = '' AND $2 = '' AND octet_length($3) = 0 AND octet_length($4) = 0 AND $5::text IS NULL AND $6::text = ''";
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
      }

      {
         using text = std::optional< std::string_view >;
         using bytes = std::optional< tao::pq::binary_view >;
         const auto sql = "SELECT $1::text = '' AND octet_length($2::bytea) = 0 AND $3::text IS NULL AND $4::bytea IS NULL";
         TEST_ASSERT( conn->execute( sql, std::string_view{}, tao::pq::binary{}, tao::pq::null, bytes{} ).as< bool >() );
         const auto empty_values = conn->prepare( "empty_values", sql );
         TEST_ASSERT( conn->execute( empty_values, text( std::in_place ), bytes( std::in_place ), text{}, bytes{} ).as< bool >() );
      }

      {
         const std::string input( "a\0b", 3 );
         const std::string_view view( input );
         const auto sql = "SELECT $1::text";
         const auto checked_text = conn->prepare( "checked_text", sql );
         const auto tr = conn->transaction();
         TEST_THROWS( tr->execute( sql, '\0' ) );
         TEST_THROWS( tr->execute( checked_text, view ) );
         TEST_THROWS( tr->execute( "SELECT $1::text[]", std::vector< std::string >{ input } ) );

         tao::pq::parameter params( "original" );
         TEST_THROWS( params.bind( input ) );
         TEST_THROWS( params.reset( "replacement", view ) );
         TEST_ASSERT( tr->execute( sql, params ).as< std::string >() == "original" );
         TEST_ASSERT( tr->execute( sql, input.c_str() ).as< std::string >() == "a" );
         TEST_ASSERT( tr->execute( checked_text, view.substr( 0, 1 ) ).as< std::string >() == "a" );
         TEST_ASSERT( tr->execute( "SELECT $1::bytea", tao::pq::to_binary_view( view ) ).as< tao::pq::binary >() == tao::pq::to_binary( input ) );
         tr->commit();
      }

      {
         const char* missing = nullptr;
         const std::vector< const char* > values{ missing, "", "NULL" };
         TEST_ASSERT( conn->execute( "SELECT $1::text[] = ARRAY[NULL, '', 'NULL']", values ).as< bool >() );

         conn->execute( "CREATE TEMP TABLE empty_values_test ( a text, b text, c text, d bytea, e text[] )" );
         {
            tao::pq::table_writer writer( conn->direct(), "COPY empty_values_test FROM STDIN" );
            TEST_THROWS( writer.insert( missing, "", std::string_view( "a\0b", 3 ), tao::pq::binary_view{}, values ) );
            writer.insert( missing, "", std::string_view{}, tao::pq::binary_view{}, values );
            TEST_ASSERT( writer.commit() == 1 );
         }
         TEST_ASSERT( conn->execute( "SELECT a IS NULL AND b = '' AND c = '' AND octet_length(d) = 0 AND e = ARRAY[NULL, '', 'NULL'] FROM empty_values_test" ).as< bool >() );
      }

      {
         std::string name = "Alice";
         tao::pq::parameter params( 0 );
         params.reset( record{ name, 41 }, std::string_view( name ) );
         name[ 0 ] = 'X';
         TEST_ASSERT( conn->execute( "SELECT $1 = 'Alice' AND $2::int = 41 AND $3 = $1", params ).as< bool >() );
      }

      {
         const auto check_inference = [ & ]( const auto& input ) {
            TEST_ASSERT( conn->execute( "SELECT $1 + 1", input ).template as< int >() == 42 );
            try {
               conn->execute( "SELECT pg_typeof($1)", input );
               TEST_FAILED;
            }
            catch( const tao::pq::indeterminate_datatype& e ) {
               TEST_ASSERT( e.sqlstate == "42P18" );
            }
         };
         check_inference( "41" );
         check_inference( std::string( "41" ) );
         check_inference( std::string_view( "41" ) );
         check_inference( tao::pq::parameter( std::string_view( "41" ) ) );

         const auto sql = "SELECT pg_typeof($1::text) = 'text'::regtype AND pg_typeof($2) = 'bytea'::regtype";
         const std::string text = "abc";
         const auto bytes = tao::pq::to_binary_view( text );
         TEST_ASSERT( conn->execute( sql, text, bytes ).as< bool >() );
         const tao::pq::parameter params( text, bytes );
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
      }

      {
         tao::pq::parameter source( 4, 2 );
         tao::pq::parameter combined;
         combined.bind( source, std::as_const( source ) );
         TEST_ASSERT( conn->execute( "SELECT $1::text || $2 || $3 || $4", combined ).as< int >() == 4242 );
         combined.reset();
         TEST_ASSERT( conn->execute( "SELECT $1::text || $2", source ).as< int >() == 42 );
      }

      {
         tao::pq::parameter combined;
         {
            tao::pq::parameter source( std::pair( std::string( 4096, 'a' ), 42 ) );
            const tao::pq::parameter copy( source );
            source.reset( 0 );
            combined.bind( copy, tao::pq::parameter( tao::pq::to_binary( std::string( "a\0b", 3 ) ), tao::pq::null ) );
         }
         const auto sql = "SELECT $1 = repeat('a', 4096) AND $2::int = 42 AND encode($3, 'hex') = '610062' AND $4::text IS NULL";
         TEST_ASSERT( conn->execute( sql, combined ).as< bool >() );

         auto copy = combined;
         combined.reset( 0 );
         auto moved = std::move( copy );
         copy.bind( 1, 2, 3, 4 );
         TEST_ASSERT( conn->execute( sql, moved ).as< bool >() );
         combined = std::move( moved );
         TEST_ASSERT( conn->execute( sql, combined ).as< bool >() );
      }

      {
         tao::pq::parameter source( 4, 2 );
         tao::pq::parameter copy;
         copy = source;
         source.reset();
         TEST_ASSERT( conn->execute( "SELECT $1::int * 10 + $2::int", copy ).as< int >() == 42 );
      }

      conn->execute( "DROP TABLE IF EXISTS tao_parameter_test" );
      conn->execute( "CREATE TABLE tao_parameter_test ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

      const auto insert_user = conn->prepare( "insert_user", "INSERT INTO tao_parameter_test ( name, age ) VALUES ( $1, $2 )" );

      {
         const auto tr = conn->transaction();

         {
            tao::pq::parameter p( "Morgan", 42 );
            tr->execute( insert_user, p );
            p.reset();
            p.bind( "Tom" );
            const tao::pq::parameter p2( 41 );
            tr->execute( insert_user, tao::pq::parameter( p, p2 ) );
         }

         {
            tao::pq::parameter p;
            std::string s = "Alice";
            p.bind( s );
            p.bind( std::move( s ) );
            p.reset( std::string( "Jerry" ), 42 + 7 );
            p.bind();
            const tao::pq::parameter p2( p );
            tr->execute( insert_user, p2 );
         }

         {
            tao::pq::parameter p;
            std::string s = "Alice";
            p.bind( std::move( s ) );
            tr->execute( insert_user, p, 44 );
         }

         tr->commit();
      }

      const auto users = conn->execute( "SELECT name, age FROM tao_parameter_test WHERE age >= $1", 40 );

      for( const auto row : users ) {
         std::cout << row[ "name" ].as< std::string >() << " is "
                   << row[ "age" ].as< unsigned >() << " years old.\n";
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
