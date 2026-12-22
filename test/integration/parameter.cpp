// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cstddef>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include <tao/pq.hpp>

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

   struct throwing_parameter
   {
      [[nodiscard]] auto to_taopq() const -> int
      {
         throw std::invalid_argument( "conversion failed" );
      }
   };

   void run()
   {
      // overwrite the default with an environment variable if needed
      const auto connection_string = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );

      // open a connection to the database
      const auto conn = tao::pq::connection::create( connection_string );

      {
         tao::pq::parameter< 5 > params( std::string( "a" ) );
         params.bind( params );
         params.reset( params );
         auto& alias = params;
         params = alias;
         params = std::move( alias );
         TEST_ASSERT( conn->execute( "SELECT $1 || $2", params ).as< std::string >() == "aa" );

         TEST_THROWS( params.bind( 3, throwing_parameter{} ) );
         TEST_THROWS( params.reset( std::string( "b" ), throwing_parameter{} ) );
         TEST_ASSERT( conn->execute( "SELECT $1 || $2", params ).as< std::string >() == "aa" );
         params.reset( 1, params, params );
         TEST_ASSERT( conn->execute( "SELECT $1::int = 1 AND $2 || $3 || $4 || $5 = 'aaaa'", params ).as< bool >() );
      }

      {
         std::string text = "Daniel";
         const char* c_string = text.c_str();
         tao::pq::parameter params( text, c_string, std::string_view( text ).substr( 1, 3 ) );
         text[ 0 ] = 'X';
         text[ 1 ] = 'Y';
         const auto sql = "SELECT $1 = 'Daniel' AND $2::text = 'Daniel' AND $3 = 'ani'";
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
         text.assign( 4096, 'z' );
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
      }

      {
         tao::pq::parameter< 6 > copy;
         {
            record user{ std::string( 4096, 'a' ), 42 };
            auto bytes = tao::pq::to_binary( std::string( "a\0b", 3 ) );
            tao::pq::parameter< 6 > source;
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
         tao::pq::parameter params( std::string_view{}, std::string_view( empty ), tao::pq::binary_view{}, tao::pq::to_binary_view( empty ), missing, "" );
         const auto sql = "SELECT $1 IS NULL AND $2 = '' AND $3 IS NULL AND octet_length($4) = 0 AND $5::text IS NULL AND $6::text = ''";
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
      }

      {
         std::string name = "Alice";
         tao::pq::parameter params( 0 );
         params.reset( record{ name, 41 }, std::string_view( name ) );
         name[ 0 ] = 'X';
         TEST_ASSERT( conn->execute( "SELECT $1 = 'Alice' AND $2::int = 41 AND $3 = $1", params ).as< bool >() );
      }

      {
         const auto sql = "SELECT pg_typeof($1) = 'text'::regtype AND pg_typeof($2) = 'bytea'::regtype";
         const std::string text = "abc";
         const auto bytes = tao::pq::to_binary_view( text );
         TEST_ASSERT( conn->execute( sql, text, bytes ).as< bool >() );
         const tao::pq::parameter params( text, bytes );
         TEST_ASSERT( conn->execute( sql, params ).as< bool >() );
      }

      {
         tao::pq::parameter< 2 > source( 4, 2 );
         tao::pq::parameter< 4 > combined;
         combined.bind( source, std::as_const( source ) );
         TEST_ASSERT( conn->execute( "SELECT $1::text || $2 || $3 || $4", combined ).as< int >() == 4242 );
         combined.reset();
         TEST_ASSERT( conn->execute( "SELECT $1::text || $2", source ).as< int >() == 42 );
      }

      {
         tao::pq::parameter< 4 > combined;
         {
            tao::pq::parameter< 8 > source( std::pair( std::string( 4096, 'a' ), 42 ) );
            tao::pq::parameter< 2 > copy( source );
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
         tao::pq::parameter< 8 > source( 4, 2 );
         tao::pq::parameter< 2 > copy;
         copy = source;
         source.reset();
         tao::pq::parameter< 4 > larger( std::move( copy ) );
         tao::pq::parameter< 2 > smaller;
         smaller = std::move( larger );
         TEST_ASSERT( conn->execute( "SELECT $1::int * 10 + $2::int", smaller ).as< int >() == 42 );
      }

      // execute statements
      conn->execute( "DROP TABLE IF EXISTS tao_parameter_test" );
      conn->execute( "CREATE TABLE tao_parameter_test ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

      // prepare statements
      conn->prepare( "insert_user", "INSERT INTO tao_parameter_test ( name, age ) VALUES ( $1, $2 )" );

      {
         // begin transaction
         const auto tr = conn->transaction();

         // execute previously prepared statements
         {
            tao::pq::parameter p( "Daniel", 42 );
            tr->execute( "insert_user", p );
            p.reset();
            p.bind( "Tom" );
            tao::pq::parameter p2( 41 );
            tr->execute( "insert_user", tao::pq::parameter( p, p2 ) );
         }

         {
            tao::pq::parameter< 2 > p;
            std::string s = "Alice";
            p.bind( s );
            p.bind( std::move( s ) );
            p.reset( std::string( "Jerry" ), 42 + 7 );
            p.bind();
            tao::pq::parameter<> p2( p );
            tr->execute( "insert_user", p2 );
         }

         {
            tao::pq::parameter< 1 > p;
            std::string s = "Alice";
            p.bind( std::move( s ) );
            tr->execute( "insert_user", p, 44 );
         }

         // commit transaction
         tr->commit();
      }

      // query data
      const auto users = conn->execute( "SELECT name, age FROM tao_parameter_test WHERE age >= $1", 40 );

      // iterate and convert results
      for( const auto& row : users ) {
         std::cout << row[ "name" ].as< std::string >() << " is "
                   << row[ "age" ].as< unsigned >() << " years old.\n";
      }

      {
         tao::pq::parameter< 1 > p;
         p.bind( 1 );
         TEST_THROWS( p.bind( 2 ) );
      }

      {
         tao::pq::parameter< 1 > p;
         tao::pq::parameter< 1 > p2;
         p.bind( 1 );
         p2.bind( 1 );
         TEST_THROWS( p.bind( p2 ) );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
