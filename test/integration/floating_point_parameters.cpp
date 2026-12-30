// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <clocale>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef _WIN32
#include <future>
#include <latch>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#endif

#include <tao/pq.hpp>

namespace
{
   void check_parameters( tao::pq::connection& c )
   {
      // Check the values on the server independently of floating-point result parsing.
      const std::vector< double > values{ 1.5, 2.5 };
      TEST_ASSERT( c.execute( "SELECT cardinality($1::float8[])", values ).as< int >() == 2 );
      TEST_ASSERT( c.execute( "SELECT $1::float8[] = ARRAY[1.5,2.5]::float8[]", values ).as< bool >() );

      TEST_ASSERT( c.execute( "SELECT $1::float8[]", values ).as< std::vector< double > >() == values );

      const tao::pq::parameter< 2 > params( 1.5F, -2.5L );
      TEST_ASSERT( c.execute( "SELECT $1::real = 1.5 AND $2::numeric = -2.5", params ).as< bool >() );

      // Keep PostgreSQL from rounding extended precision to float8.
      const auto precise = std::nextafter( 1.0L, 2.0L );
      TEST_ASSERT( c.execute( "SELECT $1::text", precise ).as< long double >() == precise );
      const tao::pq::parameter< 3 > dynamic( std::nextafter( 1.0F, 2.0F ), -0.0, precise );
      const auto result = c.execute( "SELECT $1::text, $2::text, $3::text", dynamic );
      TEST_ASSERT( result[ 0 ][ 0 ].as< float >() == std::nextafter( 1.0F, 2.0F ) );
      const auto zero = result[ 0 ][ 1 ].as< double >();
      TEST_ASSERT( ( zero == 0 ) && std::signbit( zero ) );
      TEST_ASSERT( result[ 0 ][ 2 ].as< long double >() == precise );

      const auto tr = c.transaction();
      tr->execute( "CREATE TEMP TABLE floating_params (x numeric, a float8[])" );
      tao::pq::table_writer writer( tr, "COPY floating_params FROM STDIN" );
      writer.insert( -2.5L, values );
      TEST_ASSERT( writer.commit() == 1 );
      TEST_ASSERT( tr->execute( "SELECT x = -2.5 AND a = ARRAY[1.5,2.5]::float8[] FROM floating_params" ).as< bool >() );
      tao::pq::table_reader reader( tr, "COPY floating_params TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      TEST_ASSERT( reader.row().get< long double >( 0 ) == -2.5L );
      TEST_ASSERT( reader.row().get< std::vector< double > >( 1 ) == values );
      TEST_ASSERT( !reader.get_row() );
      tr->rollback();
   }

   void check_results( tao::pq::connection& c )
   {
      const auto result = c.execute( "SELECT 1.5::real, -2.5::float8, 3.125::numeric, '1,5'::text, '+1.25'::text, '1e+2'::text" );
      TEST_ASSERT( result[ 0 ][ 0 ].as< float >() == 1.5F );
      TEST_ASSERT( result[ 0 ][ 1 ].as< double >() == -2.5 );
      TEST_ASSERT( result[ 0 ][ 2 ].as< long double >() == 3.125L );
      TEST_ASSERT( result[ 0 ][ 5 ].as< double >() == 100.0 );
      for( const auto column : { 3U, 4U } ) {
         try {
            (void)result[ 0 ][ column ].as< double >();
            TEST_FAILED;
         }
         catch( const tao::pq::conversion_error& ) {
            continue;
         }
      }
   }

#ifndef _WIN32
   void check_thread_locales()
   {
      // The main thread keeps the global decimal-comma locale.
      std::latch start( 2 );
      const auto convert = [ & ] {
         const auto current = uselocale( nullptr );
         start.arrive_and_wait();
         for( int i = 0; i < 100; ++i ) {
            const tao::pq::parameter_traits< long double > p( 1.25L );
            if( ( std::string_view( p.value< 0 >() ) != "1.25" ) || ( tao::pq::result_traits< long double >::from( "1.25" ) != 1.25L ) ) {
               TEST_FAILED;
            }
         }
         TEST_ASSERT( uselocale( nullptr ) == current );
      };
      // Apple's libc++ on macOS 15 lacks std::jthread.
      auto worker = std::async( std::launch::async, [ & ] {
         const auto locale = newlocale( LC_NUMERIC_MASK, "C", nullptr );
         TEST_ASSERT( locale != nullptr );
         const auto previous = uselocale( locale );
         TEST_ASSERT( previous != nullptr );
         convert();
         TEST_ASSERT( uselocale( previous ) == locale );
         freelocale( locale );
      } );
      convert();
      worker.get();
   }
#endif

   void check_conversions( tao::pq::connection& c )
   {
      const std::string name = std::setlocale( LC_NUMERIC, nullptr );
      std::cout << "Testing LC_NUMERIC=" << name << '\n';
      check_parameters( c );
      TEST_ASSERT( name == std::setlocale( LC_NUMERIC, nullptr ) );
      check_results( c );
      TEST_ASSERT( name == std::setlocale( LC_NUMERIC, nullptr ) );
   }

   [[nodiscard]] auto select_decimal_comma( const char* name ) -> bool
   {
      return std::setlocale( LC_NUMERIC, name ) && ( std::string_view( std::localeconv()->decimal_point ) == "," );
   }

   void run()
   {
      const auto c = tao::pq::connection::create( tao::pq::internal::test_database() );
      check_conversions( *c );

      // Only this test process changes LC_NUMERIC, before starting any threads.
      const auto required = tao::pq::internal::getenv( "TAOPQ_TEST_NUMERIC_LOCALE", "" );
      if( !required.empty() && !select_decimal_comma( required.c_str() ) ) {
         throw std::runtime_error( "Expected an installed decimal-comma locale for TAOPQ_TEST_NUMERIC_LOCALE=" + required );
      }
      if( required.empty() && !select_decimal_comma( "de_DE.UTF-8" ) && !select_decimal_comma( "fr_FR.UTF-8" ) && !select_decimal_comma( "German_Germany.1252" ) ) {
         std::cout << "No decimal-comma locale available. Tested the C locale only.\n";
         return;
      }
      check_conversions( *c );
#ifndef _WIN32
      check_thread_locales();
      TEST_ASSERT( std::string_view( std::localeconv()->decimal_point ) == "," );
#endif
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
