// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

namespace example
{
   struct rejected
   {};
}  // namespace example

template<>
struct tao::pq::result_traits< example::rejected >
{
   static constexpr bool self_contained = true;

   static auto from( const char* ) -> example::rejected
   {
      throw std::invalid_argument( "application conversion failed" );
   }
};

namespace
{
   template< typename Exception >
   void check_exception( const auto& operation )
   {
      try {
         std::ignore = operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
      }
   }

   void check_row_errors( const auto& row )
   {
      check_exception< tao::pq::result_error >( [ & ] { return row.template as< int >(); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row.template get< int >( 0 ); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row[ 1 ].template as< int >(); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return row.template get< std::vector< int > >( 2 ); } );
      check_exception< std::invalid_argument >( [ & ] { return row.template get< example::rejected >( 0 ); } );
      check_exception< std::invalid_argument >( [ & ] { return row.template get< std::vector< example::rejected > >( 2 ); } );
      check_exception< std::out_of_range >( [ & ] { return row.at( 3 ); } );
      TEST_ASSERT( !row[ 1 ].template optional< int >() );
   }

   void check_empty_results( tao::pq::connection& connection )
   {
      const auto one = connection.execute( "SELECT 1 WHERE FALSE" );
      TEST_ASSERT( one.vector< std::optional< int > >().empty() );
      check_exception< tao::pq::result_error >( [ & ] { return one.optional< std::pair< int, int > >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return one.map< int, int >(); } );

      const auto two = connection.execute( "SELECT 1, 2 WHERE FALSE" );
      TEST_ASSERT( !two.optional< std::pair< int, int > >() );
      TEST_ASSERT( two.map< int, int >().empty() );
      check_exception< tao::pq::result_error >( [ & ] { return two.optional< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return two.vector< std::optional< int > >(); } );

      const auto command = connection.execute( "RESET application_name" );
      check_exception< tao::pq::result_error >( [ & ] { return command.optional< int >(); } );
   }

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" ) );
      check_empty_results( *connection );

      const auto nulls = connection->execute( "SELECT NULL" );
      TEST_ASSERT( connection->execute( "SELECT NULL" ).is_null( 0, 0 ) );
      TEST_THROWS( connection->execute( "SELECT NULL" ).is_null( 0, 1 ) );
      TEST_THROWS( connection->execute( "SELECT NULL" ).is_null( 1, 0 ) );
      TEST_THROWS( nulls.get( 0, 0 ) );
      TEST_THROWS( nulls.get( 0, 1 ) );
      TEST_THROWS( nulls.get( 1, 0 ) );
      TEST_ASSERT( nulls[ 0 ].is_null( 0 ) );
      TEST_THROWS( nulls[ 0 ].is_null( 1 ) );
      TEST_ASSERT( nulls[ 0 ][ 0 ].is_null() );
      TEST_ASSERT( nulls[ 0 ][ 0 ] == tao::pq::null );
      TEST_ASSERT( tao::pq::null == nulls[ 0 ][ 0 ] );
      TEST_ASSERT( !( nulls[ 0 ][ 0 ] != tao::pq::null ) );
      TEST_ASSERT( !( tao::pq::null != nulls[ 0 ][ 0 ] ) );
      TEST_THROWS( nulls[ 0 ].at( 1 ) );
      TEST_THROWS( nulls.at( 1 )[ 1 ] );

      const auto numbers = connection->execute( "SELECT 42" );
      TEST_ASSERT( !connection->execute( "SELECT 42" ).is_null( 0, 0 ) );
      TEST_THROWS( connection->execute( "SELECT 42" ).is_null( 0, 1 ) );
      TEST_THROWS( connection->execute( "SELECT 42" ).is_null( 1, 0 ) );
      TEST_ASSERT( numbers.get( 0, 0 ) == std::string( "42" ) );
      TEST_THROWS( numbers.get( 0, 1 ) );
      TEST_THROWS( numbers.get( 1, 0 ) );
      TEST_ASSERT( !numbers[ 0 ].is_null( 0 ) );
      TEST_THROWS( numbers[ 0 ].is_null( 1 ) );
      TEST_ASSERT( !numbers[ 0 ][ 0 ].is_null() );
      TEST_ASSERT( numbers[ 0 ][ 0 ] != tao::pq::null );
      TEST_ASSERT( tao::pq::null != numbers[ 0 ][ 0 ] );
      TEST_ASSERT( !( numbers[ 0 ][ 0 ] == tao::pq::null ) );
      TEST_ASSERT( !( tao::pq::null == numbers[ 0 ][ 0 ] ) );
      TEST_THROWS( numbers[ 0 ].at( 1 ) );
      TEST_THROWS( numbers.at( 1 )[ 1 ] );

      const auto text = numbers.as< std::string_view >();
      const auto views = numbers.vector< std::string_view >();
      TEST_ASSERT( text == "42" );
      TEST_ASSERT( views.size() == 1 && views.front() == text );
      TEST_ASSERT( numbers[ 0 ][ 0 ].as< std::string_view >() == text );
      TEST_ASSERT( connection->execute( "SELECT 42" ).as< std::string >() == "42" );

      int sum = 0;
      for( const auto row : connection->execute( "VALUES (1), (2)" ) ) {
         sum += row.as< int >();
      }
      TEST_ASSERT( sum == 3 );

      TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( connection->execute( "SELECT 1764" ).optional< int >() == 1764 );
      TEST_ASSERT( !connection->execute( "SELECT 64 WHERE FALSE" ).optional< int >() );
      TEST_ASSERT( !connection->execute( "SELECT NULL" ).as< std::optional< int > >() );

      TEST_ASSERT( connection->execute( "SELECT 42" ).tuple< int >() == std::tuple< int >( 42 ) );
      TEST_ASSERT( connection->execute( "SELECT 42" ).tuple< std::optional< int > >() == std::tuple< std::optional< int > >( 42 ) );
      TEST_ASSERT( connection->execute( "SELECT NULL" ).tuple< std::optional< int > >() == std::tuple< std::optional< int > >( std::nullopt ) );
      TEST_THROWS( connection->execute( "SELECT NULL" ).tuple< int >() );

      TEST_ASSERT( connection->execute( "SELECT 1, 2" ).pair< int, int >() == std::pair< int, int >( 1, 2 ) );
      TEST_ASSERT( connection->execute( "SELECT 1, 2, 3, 4" ).tuple< int, int, int, int >() == std::tuple< int, int, int, int >( 1, 2, 3, 4 ) );

      TEST_ASSERT( connection->execute( "SELECT 42" ).columns() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 42" ).vector< int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 42" ).list< int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 42" ).set< int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 42" ).multiset< int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 42" ).unordered_set< int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 42" ).unordered_multiset< int >().size() == 1 );

      TEST_THROWS( connection->execute( "SELECT 42" ).as< bool >() );

      TEST_ASSERT( connection->execute( "SELECT 1, 2" ).columns() == 2 );
      TEST_ASSERT( connection->execute( "SELECT 1, 2" ).map< int, int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 1, 2" ).multimap< int, int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 1, 2" ).unordered_map< int, int >().size() == 1 );
      TEST_ASSERT( connection->execute( "SELECT 1, 2" ).unordered_multimap< int, int >().size() == 1 );

      TEST_ASSERT( connection->execute( "SELECT 1 UNION ALL SELECT 2" ).list< int >().size() == 2 );
      TEST_ASSERT( connection->execute( "SELECT 1, 2, 3, 4 UNION ALL SELECT 5, 6, 7, 8" ).list< std::tuple< int, int, int, int > >().size() == 2 );
      TEST_ASSERT( connection->execute( "SELECT 1, 2 UNION ALL SELECT 2, 5 UNION ALL SELECT 3, 42" ).map< int, int >().size() == 3 );

      const auto result = connection->execute( "SELECT 1 AS a, 2 AS B, 3 AS \"C\"" );

      TEST_ASSERT( result.has_rows_affected() );
      TEST_ASSERT( !result.empty() );
      TEST_ASSERT( result.size() == 1 );
      TEST_ASSERT( result.columns() == 3 );
      TEST_ASSERT( result.at( 0 ).columns() == 3 );
      TEST_THROWS( result.at( 1 ) );

      TEST_ASSERT( result.name( 0 ) == "a" );
      TEST_ASSERT( result.name( 1 ) == "b" );
      TEST_ASSERT( result.name( 2 ) == "C" );

      TEST_ASSERT( result.index( "a" ) == 0 );
      TEST_ASSERT( result.index( "A" ) == 0 );
      TEST_ASSERT( result.index( "\"a\"" ) == 0 );
      TEST_THROWS( result.index( "\"A\"" ) );

      TEST_ASSERT( result.index( "b" ) == 1 );
      TEST_ASSERT( result.index( "B" ) == 1 );
      TEST_ASSERT( result.index( "\"b\"" ) == 1 );
      TEST_THROWS( result.index( "\"B\"" ) );

      TEST_THROWS( result.index( "c" ) );
      TEST_THROWS( result.index( "C" ) );
      TEST_THROWS( result.index( "\"c\"" ) );
      TEST_ASSERT( result.index( "\"C\"" ) == 2 );

      const auto empty = connection->execute( "SELECT 42 WHERE FALSE" );
      const auto multiple = connection->execute( "SELECT 1 UNION ALL SELECT 2" );
      check_exception< tao::pq::result_error >( [ & ] { return empty.as< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return multiple.as< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return multiple.optional< int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return connection->execute( "SELECT 42" ).pair< int, int >(); } );
      check_exception< tao::pq::result_error >( [ & ] { return connection->execute( "SELECT 1, 2" ).as< int >(); } );

      check_exception< tao::pq::conversion_error >( [ & ] { return connection->execute( "SELECT NULL" ).optional< int >(); } );
      check_exception< tao::pq::conversion_error >( [ & ] { return connection->execute( "SELECT 'abc'" ).as< int >(); } );
      check_exception< tao::pq::invalid_text_representation >( [ & ] { return connection->execute( "SELECT 'abc'::integer" ); } );

      const auto invalid = connection->execute( "SELECT 'bad', NULL, '{bad}'" );
      check_row_errors( invalid[ 0 ] );
      {
         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT 'bad', NULL, '{bad}') TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         check_row_errors( reader.row() );
      }

      TEST_THROWS( connection->execute( "SELECT ''" ).as< char >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< char >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< signed char >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< signed char >() );
      TEST_THROWS( connection->execute( "SELECT -129" ).as< signed char >() );
      TEST_ASSERT( connection->execute( "SELECT -128" ).as< signed char >() == -128 );
      TEST_ASSERT( connection->execute( "SELECT 127" ).as< signed char >() == 127 );
      TEST_THROWS( connection->execute( "SELECT 128" ).as< signed char >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< unsigned char >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< unsigned char >() );
      TEST_ASSERT( connection->execute( "SELECT 255" ).as< unsigned char >() == 255 );
      TEST_THROWS( connection->execute( "SELECT 256" ).as< unsigned char >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< short >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< short >() );
      TEST_THROWS( connection->execute( "SELECT -32769" ).as< short >() );
      TEST_ASSERT( connection->execute( "SELECT -32768" ).as< short >() == -32768 );
      TEST_ASSERT( connection->execute( "SELECT 32767" ).as< short >() == 32767 );
      TEST_THROWS( connection->execute( "SELECT 32768" ).as< short >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< unsigned short >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< unsigned short >() );
      TEST_ASSERT( connection->execute( "SELECT 65535" ).as< unsigned short >() == 65535 );
      TEST_THROWS( connection->execute( "SELECT 65536" ).as< unsigned short >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< int >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< int >() );
      TEST_THROWS( connection->execute( "SELECT -2147483649" ).as< int >() );
      TEST_ASSERT( connection->execute( "SELECT -2147483648" ).as< int >() == -2147483648LL );
      TEST_ASSERT( connection->execute( "SELECT 2147483647" ).as< int >() == 2147483647 );
      TEST_THROWS( connection->execute( "SELECT 2147483648" ).as< int >() );

      TEST_THROWS( connection->execute( "SELECT ''" ).as< unsigned >() );
      TEST_THROWS( connection->execute( "SELECT 'Hallo'" ).as< unsigned >() );
      TEST_ASSERT( connection->execute( "SELECT 4294967295" ).as< unsigned >() == 4294967295 );
      TEST_THROWS( connection->execute( "SELECT 4294967296" ).as< unsigned >() );

      TEST_THROWS( connection->execute( "SELECT '42 FOO'" ).as< unsigned >() );
      TEST_THROWS( connection->execute( "SELECT '42BAR'" ).as< unsigned >() );

      int count = 0;
      for( const auto& row : connection->execute( "SELECT 1 UNION ALL SELECT 2" ) ) {
         for( const auto& field : row ) {
            TEST_ASSERT( field.as< int >() == ++count );
         }
      }
      TEST_ASSERT( count == 2 );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
