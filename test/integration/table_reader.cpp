// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/compare.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <cstddef>
#include <exception>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   // Result traits and container operations can reach the reader through an alias.
   thread_local std::function< void() > callback;

   struct converted_text
   {
      std::string text;
   };

   struct converted_pair
   {
      int sum;

      static auto from_taopq( const int first, const int second ) -> converted_pair
      {
         callback();
         return { first + second };
      }
   };

   struct collecting_rows
   {
      using value_type = int;

      collecting_rows()
      {
         callback();
      }

      [[nodiscard]] auto end() const noexcept -> int
      {
         return 0;
      }

      void insert( int, int )
      {
         callback();
      }
   };
}  // namespace

template<>
struct tao::pq::result_traits< converted_text >
{
   static constexpr bool self_contained = true;

   static auto from( const char* value ) -> converted_text
   {
      callback();
      return { value };
   }

   static auto null() -> converted_text
   {
      callback();
      return { "null" };
   }
};

namespace
{
   template< typename Exception >
   void expect_exception( const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
      }
   }

   void check_nested_operations( tao::pq::table_reader& reader )
   {
      TEST_ASSERT( reader.columns() == 1 );
      expect_exception< std::logic_error >( [ & ] { reader.drain(); } );
      expect_exception< std::logic_error >( [ & ] { reader.cancel(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.get_raw_data(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.parse_row(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.get_row(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.begin(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.as_container< std::vector< int > >(); } );
   }

   void check_conversion_callbacks( tao::pq::connection& connection )
   {
      tao::pq::table_reader reader( connection.direct(), "COPY (VALUES (1, 2), (3, NULL), (4, 5)) TO STDOUT" );
      auto it = reader.begin();
      unsigned calls = 0;
      callback = [ & ] {
         ++calls;
         TEST_ASSERT( reader.has_row() );
         TEST_ASSERT( reader.row().fields().size() == 2 );
         TEST_ASSERT( reader.row().get< int >( 0 ) == 1 );
         expect_exception< tao::pq::conversion_error >( [ & ] { std::ignore = reader.row().get< bool >( 1 ); } );
      };
      TEST_ASSERT( ( *it )[ 0 ].as< converted_text >().text == "1" );
      TEST_ASSERT( it->as< converted_pair >().sum == 3 );
      TEST_ASSERT( calls == 2 );

      ++it;
      const auto missing = it->slice( 1, 1 )[ 0 ];
      callback = [ & ] { TEST_ASSERT( it->get< int >( 0 ) == 3 ); };
      TEST_ASSERT( missing.as< converted_text >().text == "null" );
      callback = [] { throw std::runtime_error( "conversion failed" ); };
      expect_exception< std::runtime_error >( [ & ] { std::ignore = it->get< converted_text >( 1 ); } );
      TEST_ASSERT( it->is_null( 1 ) );
      TEST_ASSERT( it->get< int >( 0 ) == 3 );
      expect_exception< std::runtime_error >( [ & ] { std::ignore = it->get< converted_text >( 0 ); } );
      TEST_ASSERT( it->get< int >( 0 ) == 3 );
      ++it;
      expect_exception< std::runtime_error >( [ & ] { std::ignore = it->as< converted_pair >(); } );
      TEST_ASSERT( it->as< std::pair< int, int > >() == std::pair( 4, 5 ) );
      ++it;
      TEST_ASSERT( it == reader.end() );

      tao::pq::table_reader typed( connection.direct(), "COPY (SELECT 1, 2) TO STDOUT" );
      const auto pairs = typed.iter< converted_pair >();
      auto current = pairs.begin();
      expect_exception< std::runtime_error >( [ & ] { std::ignore = *current; } );
      callback = [ & ] { TEST_ASSERT( typed.row().get< int >( 1 ) == 2 ); };
      TEST_ASSERT( ( *current ).sum == 3 );
      callback = {};
      TEST_ASSERT( ++current == pairs.end() );
   }

   void check_collection_callbacks( tao::pq::connection& connection )
   {
      tao::pq::table_reader reader( connection.direct(), "COPY (VALUES (1), (2), (3)) TO STDOUT" );
      // Reentry from the container constructor must fail before reading the first row.
      callback = [ & ] { std::ignore = reader.get_row(); };
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.as_container< collecting_rows >(); } );
      TEST_ASSERT( !reader.has_row() );

      unsigned calls = 0;
      callback = [ & ] {
         ++calls;
         check_nested_operations( reader );
         if( reader.has_row() && ( reader.row().as< int >() == 2 ) ) {
            reader.cancel();
         }
      };
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.as_container< collecting_rows >(); } );
      TEST_ASSERT( calls == 3 );
      TEST_ASSERT( reader.row().as< int >() == 2 );
      const auto remaining = reader.as_container< std::vector< converted_text > >();
      TEST_ASSERT( calls == 4 );
      TEST_ASSERT( ( remaining.size() == 1 ) && ( remaining.front().text == "3" ) );
      callback = {};
      TEST_ASSERT( !reader.has_row() );
   }

   void check_temporary_reader( tao::pq::connection& connection )
   {
      const auto tr = connection.transaction();
      constexpr auto statement = "COPY (VALUES ('first'), ('second')) TO STDOUT";
      const auto values = tao::pq::table_reader( tr, statement ).as_container< std::vector< std::string > >();
      TEST_ASSERT( values == std::vector< std::string >{ "first", "second" } );

      std::vector< std::string > visited;
      for( const auto row : tao::pq::table_reader( tr, statement ) ) {
         visited.emplace_back( row.as< std::string_view >() );
      }
      TEST_ASSERT( visited == values );
      tr->commit();
   }

   void check_read_callbacks( tao::pq::connection& connection )
   {
      const auto tr = connection.transaction();
      tao::pq::table_reader reader( tr, "COPY (VALUES ('first'), ('second row')) TO STDOUT" );
      unsigned reads = 0;
      bool finished = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.get_copy_data.result = [ & ]( const auto&, int bytes ) {
         if( bytes > 0 ) {
            TEST_ASSERT( !reader.has_row() );
            check_nested_operations( reader );
            ++reads;
         }
      };
      logger->connection.get_result.before = [ & ]( const auto&, auto ) {
         check_nested_operations( reader );
         finished = true;
      };
      connection.set_log_handler( logger );
      TEST_ASSERT( reader.get_raw_data() == "first\n" );
      TEST_ASSERT( reader.parse_row() );
      TEST_ASSERT( reader.row().as< std::string_view >() == "first" );
      TEST_ASSERT( reader.get_row() );
      TEST_ASSERT( reader.row().as< std::string_view >() == "second row" );
      TEST_ASSERT( !reader.get_row() );
      reader.drain();
      connection.reset_log_handler();
      TEST_ASSERT( reads == 2 );
      TEST_ASSERT( finished );
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
      tr->commit();
   }

   void check_cleanup_callbacks( tao::pq::connection& connection )
   {
      bool cancelled = false;
      {
         tao::pq::table_reader reader( connection.direct(), "COPY (SELECT 1) TO STDOUT" );
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.cancel.before = [ & ]( const auto& ) {
            check_nested_operations( reader );
            cancelled = true;
         };
         connection.set_log_handler( logger );
         reader.cancel();
         connection.reset_log_handler();
         reader.cancel();
      }
      TEST_ASSERT( cancelled );

      for( const bool automatic : { false, true } ) {
         bool drained = false;
         {
            tao::pq::table_reader reader( connection.direct(), "COPY (VALUES (1), (2)) TO STDOUT" );
            TEST_ASSERT( reader.get_row() );
            const auto logger = std::make_shared< tao::pq::log >();
            logger->connection.cancel.before = []( const auto& ) { TEST_FAILED; };
            logger->connection.get_copy_data.before = [ & ]( const auto& ) {
               check_nested_operations( reader );
               drained = true;
            };
            connection.set_log_handler( logger );
            if( !automatic ) {
               reader.drain();
               TEST_ASSERT( drained );
            }
         }
         connection.reset_log_handler();
         TEST_ASSERT( drained );
         TEST_ASSERT( connection.execute( "SELECT 42" ).as< int >() == 42 );
      }
   }

   void check_finished_reader( tao::pq::table_reader& reader )
   {
      TEST_ASSERT( !reader.has_row() );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.row(); } );
      TEST_ASSERT( !reader.parse_row() );
      TEST_ASSERT( !reader.get_row() );
      TEST_ASSERT( reader.begin() == reader.end() );
   }

   void check_drain( tao::pq::connection& connection )
   {
      const auto tr = connection.transaction();
      tao::pq::table_reader empty( tr, "COPY (SELECT 1 WHERE false) TO STDOUT" );
      empty.drain();

      constexpr auto statement = "COPY (VALUES (1), (2)) TO STDOUT";
      tao::pq::table_reader reader( tr, statement );
      std::optional< int > first;
      if( reader.get_row() ) {
         first = reader.row().as< int >();
      }
      reader.drain();

      TEST_ASSERT( first == 1 );
      check_finished_reader( reader );
      reader.drain();
      reader.cancel();
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );

      tao::pq::table_reader raw( tr, statement );
      TEST_ASSERT( raw.get_raw_data() == "1\n" );
      raw.drain();
      TEST_ASSERT( !raw.parse_row() );
      TEST_ASSERT( raw.get_raw_data().empty() );

      tao::pq::table_reader binary( tr, "COPY (VALUES (1), (2)) TO STDOUT WITH (FORMAT binary)" );
      TEST_ASSERT( !binary.get_raw_data().empty() );
      binary.drain();
      TEST_ASSERT( binary.get_raw_data().empty() );

      tr->commit();
   }

   void check_drain_errors( tao::pq::connection& connection )
   {
      const auto tr = connection.transaction();
      tao::pq::table_reader reader( tr, "COPY (SELECT 10 / i FROM generate_series(2, 0, -1) i) TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      expect_exception< tao::pq::division_by_zero >( [ & ] { reader.drain(); } );
      TEST_ASSERT( !reader.has_row() );
      reader.drain();
      TEST_ASSERT( connection.transaction_status() == tao::pq::transaction_status::error );
      tr->rollback();

      // Produce SQLSTATE 57014 without racing a cancellation request against COPY.
      connection.execute( "CREATE FUNCTION pg_temp.cancel_copy() RETURNS integer LANGUAGE plpgsql AS $$ "
                          "BEGIN RAISE EXCEPTION 'cancelled' USING ERRCODE = '57014'; END $$" );
      tao::pq::table_reader cancelled( connection.direct(), "COPY (SELECT pg_temp.cancel_copy()) TO STDOUT" );
      expect_exception< tao::pq::query_canceled >( [ & ] { cancelled.drain(); } );
      TEST_ASSERT( connection.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_drain_savepoint( tao::pq::connection& connection )
   {
      connection.execute( "CREATE TEMP TABLE reader_recovery (id integer)" );
      const auto tr = connection.transaction();
      tr->execute( "INSERT INTO reader_recovery VALUES (42)" );
      const auto child = tr->subtransaction();
      tao::pq::table_reader reader( child, "COPY (SELECT 10 / i FROM generate_series(2, 0, -1) i) TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      expect_exception< tao::pq::division_by_zero >( [ & ] { reader.drain(); } );
      TEST_ASSERT( connection.transaction_status() == tao::pq::transaction_status::error );
      child->rollback();

      tao::pq::table_reader check( tr, "COPY reader_recovery TO STDOUT" );
      TEST_ASSERT( check.as_container< std::vector< int > >() == std::vector< int >{ 42 } );
      tr->commit();
   }

   void check_drain_writes( tao::pq::connection& connection )
   {
      constexpr auto count_rows = "SELECT count(*) FROM drained";
      connection.execute( "CREATE TEMP TABLE drained (id integer)" );
      tao::pq::table_reader direct( connection.direct(), "COPY (INSERT INTO drained VALUES (1), (2) RETURNING id) TO STDOUT" );
      TEST_ASSERT( direct.get_row() );
      direct.drain();
      TEST_ASSERT( connection.execute( count_rows ).as< int >() == 2 );

      const auto tr = connection.transaction();
      tao::pq::table_reader reader( tr, "COPY (INSERT INTO drained VALUES (3), (4) RETURNING id) TO STDOUT" );
      reader.drain();
      TEST_ASSERT( tr->execute( count_rows ).as< int >() == 4 );
      tr->rollback();
      TEST_ASSERT( connection.execute( count_rows ).as< int >() == 2 );
   }

   void check_unexpected_response( tao::pq::connection& connection )
   {
      connection.execute( "CREATE TEMP TABLE reader_tag (value integer)" );
      enum class finish
      {
         read,
         cancel,
         drain,
         destructor
      };
      for( const auto action : { finish::read, finish::cancel, finish::drain, finish::destructor } ) {
         bool injected = false;
         std::exception_ptr cleanup_error;
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.get_result.before = [ & ]( const auto&, auto ) {
            if( !injected ) {
               // Replace the final COPY response with another successful command carrying a count.
               auto* raw = connection.underlying_raw_ptr();
               PQclear( PQgetResult( raw ) );
               TEST_ASSERT( PQgetResult( raw ) == nullptr );
               TEST_ASSERT( PQsendQuery( raw, "DELETE FROM reader_tag WHERE false" ) == 1 );
               injected = true;
            }
         };
         logger->table_reader.destructor_cleanup_failed = [ & ]( const auto& ) { cleanup_error = std::current_exception(); };
         {
            tao::pq::table_reader reader( connection.direct(), "COPY (SELECT 1) TO STDOUT" );
            TEST_ASSERT( reader.get_row() );
            connection.set_log_handler( logger );
            if( action != finish::destructor ) {
               expect_exception< tao::pq::result_error >( [ & ] {
                  if( action == finish::read ) {
                     std::ignore = reader.get_row();
                  }
                  else if( action == finish::cancel ) {
                     reader.cancel();
                  }
                  else {
                     reader.drain();
                  }
               } );
               TEST_ASSERT( !reader.has_row() );
               TEST_ASSERT( !reader.get_row() );
               reader.drain();
               reader.cancel();
               TEST_ASSERT( connection.execute( "SELECT 42" ).as< int >() == 42 );
            }
         }
         connection.reset_log_handler();
         TEST_ASSERT( injected );
         TEST_ASSERT( ( cleanup_error != nullptr ) == ( action == finish::destructor ) );
         if( cleanup_error ) {
            expect_exception< tao::pq::result_error >( [ & ] { std::rethrow_exception( cleanup_error ); } );
         }
         TEST_ASSERT( connection.execute( "SELECT 42" ).as< int >() == 42 );
      }
   }

   void check_poll_reentry( tao::pq::connection& connection )
   {
      // Force a read beyond libpq's initial input buffer.
      tao::pq::table_reader reader( connection.direct(), "COPY (SELECT repeat('x', 1048576)) TO STDOUT" );
      connection.set_poll_callback( [ & ]( auto, auto ) {
         reader.cancel();
         return tao::pq::poll::status::timeout;
      } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.get_row(); } );
      connection.reset_poll_callback();
      TEST_ASSERT( reader.get_row() );
      TEST_ASSERT( reader.row().as< std::string_view >().size() == 1048576 );
      TEST_ASSERT( !reader.get_row() );
   }

   void check_row_access( tao::pq::connection& connection )
   {
      tao::pq::table_reader reader( connection.direct(), "COPY (VALUES (1, 2, 3), (4, 5, 6)) TO STDOUT" );
      static_assert( !noexcept( reader.row() ) );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.row(); } );

      const auto it = reader.begin();
      static_assert( !noexcept( *it ) );
      static_assert( !noexcept( it.operator->() ) );
      const auto row = *it;
      const auto slice = row.slice( 1, 2 );
      const auto field = slice.at( 1 );
      TEST_ASSERT( field.as< int >() == 3 );
      TEST_ASSERT( slice.slice( 1, 1 ).as< int >() == 3 );
      constexpr auto max = std::numeric_limits< std::size_t >::max();
      expect_exception< std::invalid_argument >( [ & ] { std::ignore = row.slice( 0, 0 ); } );
      expect_exception< std::out_of_range >( [ & ] { std::ignore = row.slice( max, 2 ); } );
      expect_exception< std::out_of_range >( [ & ] { std::ignore = row.slice( 1, max ); } );
      expect_exception< std::out_of_range >( [ & ] { std::ignore = slice.slice( 2, 1 ); } );
      expect_exception< std::out_of_range >( [ & ] { std::ignore = slice.at( max ); } );
      expect_exception< std::out_of_range >( [ & ] { std::ignore = slice.get< std::tuple< int, int > >( max ); } );
      TEST_ASSERT( field.as< int >() == 3 );

      TEST_ASSERT( reader.get_raw_data() == "4\t5\t6\n" );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.row(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = *it; } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = it->columns(); } );
      // Bounds errors take precedence even when there is no current parsed row.
      expect_exception< std::out_of_range >( [ & ] { std::ignore = slice.at( 2 ); } );
      expect_exception< std::invalid_argument >( [ & ] { std::ignore = slice.slice( max, 0 ); } );
      expect_exception< std::out_of_range >( [ & ] { std::ignore = slice.slice( 1, max ); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = row.at( 0 ); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = row.fields(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = slice.fields(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = slice.slice( 0, 1 ); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = field.get(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = field.size(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = field.view(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = field.is_null(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = field.as< int >(); } );
      TEST_ASSERT( reader.parse_row() );
      TEST_ASSERT( reader.row().get< int >( 2 ) == 6 );
      TEST_ASSERT( !reader.get_row() );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.row(); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = *reader.end(); } );
   }

   void check_utf8_copy( tao::pq::connection& connection )
   {
      using namespace tao::pq;
      const auto tr = connection.transaction();
      tr->execute( "CREATE TEMP TABLE utf8_copy_test ( a TEXT, b TEXT, c TEXT )" );
      constexpr std::string_view text = "caf\xc3\xa9\t\xe2\x82\xac\\\n";
      table_writer writer( tr, "COPY utf8_copy_test FROM STDIN" );
      writer.insert( text, "", null );
      TEST_ASSERT( writer.commit() == 1 );

      table_reader reader( tr, "COPY utf8_copy_test TO STDOUT" );
      TEST_ASSERT( reader.get_raw_data() == "caf\xc3\xa9\\t\xe2\x82\xac\\\\\\n\t\t\\N\n" );
      TEST_ASSERT( !reader.has_row() );
      TEST_ASSERT( reader.parse_row() );
      TEST_ASSERT( reader.has_row() );
      const auto row = reader.row();
      TEST_ASSERT( row.fields().size() == 3 );
      TEST_ASSERT( row.fields().front() == text );
      static_assert( noexcept( row.begin() ) && noexcept( row.end() ) );
      static_assert( noexcept( row.cbegin() ) && noexcept( row.cend() ) );
      static_assert( noexcept( row[ 0 ].index() ) );
      TEST_ASSERT( row[ 1 ] != null );
      TEST_ASSERT( null != row[ 1 ] );
      TEST_ASSERT( row[ 2 ] == null );
      TEST_ASSERT( null == row[ 2 ] );
      const auto values = row.as< std::tuple< std::string, std::string, std::optional< std::string > > >();
      TEST_ASSERT( !reader.get_row() );
      tr->rollback();
      TEST_ASSERT( std::get< 0 >( values ) == text );
      TEST_ASSERT( std::get< 1 >( values ).empty() );
      TEST_ASSERT( !std::get< 2 >( values ) );
   }

   void check_reader_columns( tao::pq::connection& connection )
   {
      const auto tr = connection.direct();
      tao::pq::table_reader empty( tr, "COPY (SELECT 1, 2 WHERE FALSE) TO STDOUT" );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = empty.as_container< std::vector< int > >(); } );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = empty.iter< int >(); } );
      TEST_ASSERT( empty.as_container< std::map< int, int > >().empty() );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = empty.iter< int >(); } );
      const auto values = empty.iter< std::tuple< int, int > >();
      TEST_ASSERT( values.begin() == values.end() );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = empty.as_container< std::vector< int > >(); } );

      tao::pq::table_reader reader( tr, "COPY (VALUES (1), (2)) TO STDOUT" );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = reader.as_container< std::map< int, int > >(); } );
      TEST_ASSERT( !reader.has_row() );
      TEST_ASSERT( reader.get_row() );
      const auto first = reader.row().as< std::string_view >();
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = reader.as_container< std::map< int, int > >(); } );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = reader.iter< std::tuple< int, int > >(); } );
      TEST_ASSERT( reader.row().as< int >() == 1 );
      TEST_ASSERT( first == "1" );
      TEST_ASSERT( reader.as_container< std::vector< int > >() == std::vector< int >{ 2 } );

      tao::pq::table_reader pairs( tr, "COPY (VALUES (1, 10), (1, 11), (2, 20)) TO STDOUT" );
      const auto entries = pairs.as_container< std::multimap< int, int > >();
      TEST_ASSERT( ( entries.size() == 3 ) && ( entries.count( 1 ) == 2 ) );
      TEST_ASSERT( !pairs.get_row() );

      tao::pq::table_reader cancelled( tr, "COPY (SELECT 1) TO STDOUT" );
      cancelled.cancel();
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = cancelled.as_container< std::map< int, int > >(); } );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = cancelled.iter< std::tuple< int, int > >(); } );
      const auto rest = cancelled.iter< int >();
      TEST_ASSERT( rest.begin() == rest.end() );
      TEST_ASSERT( cancelled.as_container< std::vector< int > >().empty() );
   }

   void check_binary_copy( tao::pq::connection& connection )
   {
      const auto tr = connection.transaction();
      tao::pq::table_reader reader( tr, "COPY (VALUES (42), (73)) TO STDOUT WITH (FORMAT binary)" );
      TEST_ASSERT( reader.columns() == 1 );
      expect_exception< std::logic_error >( [ & ] { std::ignore = reader.row(); } );
      TEST_ASSERT( !reader.parse_row() );
      const auto reject = [ & ]( const auto& operation ) {
         try {
            operation();
            TEST_FAILED;
         }
         catch( const std::logic_error& e ) {
            TEST_ASSERT( std::string_view( e.what() ) == "cannot read typed rows from binary COPY, use raw reads" );
            TEST_ASSERT( !reader.has_row() );
         }
      };
      reject( [ & ] { std::ignore = reader.get_row(); } );
      reject( [ & ] { std::ignore = reader.begin(); } );
      reject( [ & ] { std::ignore = reader.iter< int >(); } );
      reject( [ & ] { std::ignore = reader.iter< std::tuple< int, int > >(); } );
      reject( [ & ] { std::ignore = reader.as_container< std::vector< int > >(); } );
      reject( [ & ] { std::ignore = reader.as_container< std::map< int, int > >(); } );

      // Rejected typed reads must leave the entire binary stream available.
      std::string data;
      while( true ) {
         const auto chunk = reader.get_raw_data();
         if( chunk.empty() ) {
            break;
         }
         const std::string original( chunk );
         reject( [ & ] { std::ignore = reader.parse_row(); } );
         TEST_ASSERT( chunk == original );
         data.append( chunk );
      }
      TEST_ASSERT( !reader.parse_row() );
      TEST_ASSERT( !reader.get_row() );

      tr->execute( "CREATE TEMP TABLE binary_copy_test ( value INTEGER )" );
      tao::pq::table_writer writer( tr, "COPY binary_copy_test FROM STDIN WITH (FORMAT binary)" );
      writer.insert_raw( data );
      TEST_ASSERT( writer.commit() == 2 );
      TEST_ASSERT( tr->execute( "SELECT sum(value) FROM binary_copy_test" ).as< int >() == 115 );
      tr->rollback();
   }

   void check_parse_recovery( tao::pq::connection& connection )
   {
      // CSV leaves the tab in the second value unescaped. The text parser sees an extra column.
      constexpr auto statement = "COPY (VALUES ('before'), (E'bad\\trow'), ('after')) TO STDOUT WITH (FORMAT csv)";
      const auto tr = connection.transaction();
      std::vector< std::string > visited;
      expect_exception< tao::pq::result_error >( [ & ] {
         tao::pq::table_reader reader( tr, statement );
         for( const auto row : reader ) {
            visited.push_back( row.as< std::string >() );
         }
      } );
      TEST_ASSERT( visited == std::vector< std::string >{ "before" } );
      // Unwinding drains the remaining data and releases the transaction guard.
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );

      tao::pq::table_reader reader( tr, statement );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = reader.as_container< std::vector< std::string > >(); } );
      TEST_ASSERT( !reader.has_row() );
      TEST_ASSERT( !reader.parse_row() );
      expect_exception< std::logic_error >( [ & ] { tr->execute( "SELECT 1" ); } );
      TEST_ASSERT( reader.as_container< std::vector< std::string > >() == std::vector< std::string >{ "after" } );
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );

      // Conversion fails after parsing, so the caller can still inspect the current row.
      tao::pq::table_reader numbers( tr, "COPY (VALUES ('1'), ('bad'), ('3')) TO STDOUT" );
      expect_exception< tao::pq::conversion_error >( [ & ] { std::ignore = numbers.as_container< std::list< int > >(); } );
      TEST_ASSERT( numbers.has_row() );
      TEST_ASSERT( numbers.row().as< std::string_view >() == "bad" );
      TEST_ASSERT( numbers.as_container< std::vector< int > >() == std::vector< int >{ 3 } );

      // A conversion failure leaves the row available. Draining skips the malformed text that follows.
      tao::pq::table_reader invalid( tr, statement );
      TEST_ASSERT( invalid.get_row() );
      expect_exception< tao::pq::conversion_error >( [ & ] { std::ignore = invalid.row().as< int >(); } );
      invalid.drain();
      TEST_ASSERT( !invalid.has_row() );
      tr->commit();

      tao::pq::table_reader discarded( connection.direct(), statement );
      TEST_ASSERT( discarded.get_row() );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = discarded.get_row(); } );
      discarded.drain();
      TEST_ASSERT( connection.execute( "SELECT 42" ).as< int >() == 42 );

      const auto cancel_tr = connection.transaction();
      tao::pq::table_reader cancelled( cancel_tr, statement );
      TEST_ASSERT( cancelled.get_row() );
      expect_exception< tao::pq::result_error >( [ & ] { std::ignore = cancelled.get_row(); } );
      cancelled.cancel();
      cancelled.drain();
      TEST_ASSERT( !cancelled.get_row() );
      // The server may already have completed COPY when cancellation arrives.
      cancel_tr->rollback();
      TEST_ASSERT( connection.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void check_parse_and_cleanup_failure( tao::pq::connection& connection )
   {
      const auto tr = connection.transaction();
      std::exception_ptr cleanup_error;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->table_reader.destructor_cleanup_failed = [ & ]( const auto& ) { cleanup_error = std::current_exception(); };
      connection.set_log_handler( logger );
      // Decoding the first row fails locally. Draining COPY encounters a separate server error.
      expect_exception< tao::pq::result_error >( [ & ] {
         tao::pq::table_reader reader( tr, "COPY (SELECT CASE WHEN i = 1 THEN NULL ELSE 10 / i END FROM generate_series(1,0,-1) i) TO STDOUT WITH (NULL E'\\\\q')" );
         std::ignore = reader.get_row();
      } );
      connection.reset_log_handler();
      TEST_ASSERT( cleanup_error );
      expect_exception< tao::pq::division_by_zero >( [ & ] { std::rethrow_exception( cleanup_error ); } );
      TEST_ASSERT( connection.transaction_status() == tao::pq::transaction_status::error );
      tr->rollback();
      TEST_ASSERT( connection.execute( "SELECT 42" ).as< int >() == 42 );
   }

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::test_database() );
      check_conversion_callbacks( *connection );
      check_collection_callbacks( *connection );
      check_temporary_reader( *connection );
      check_read_callbacks( *connection );
      check_cleanup_callbacks( *connection );
      check_drain( *connection );
      check_drain_errors( *connection );
      check_drain_savepoint( *connection );
      check_drain_writes( *connection );
      check_unexpected_response( *connection );
      check_poll_reentry( *connection );
      check_row_access( *connection );
      check_utf8_copy( *connection );
      check_reader_columns( *connection );
      check_binary_copy( *connection );
      check_parse_recovery( *connection );
      check_parse_and_cleanup_failure( *connection );
      connection->execute( "DROP TABLE IF EXISTS tao_table_reader_test" );
      connection->execute( "CREATE TABLE tao_table_reader_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );

      const auto check_start_failure = []( const auto& start_copy ) {
         const auto pool = tao::pq::connection_pool::create( tao::pq::internal::test_database() );
         {
            const auto c = pool->connection();
            const auto tr = c->direct();
            struct poll_failure
            {};
            c->set_poll_callback( []( auto, auto ) -> tao::pq::poll::status { throw poll_failure{}; } );
            try {
               start_copy( tr );
               TEST_ASSERT( false );
            }
            catch( const poll_failure& ) {
               TEST_ASSERT( !c->is_open() );
            }
            expect_exception< tao::pq::connection_error >( [ & ] { start_copy( tr ); } );
         }
         TEST_ASSERT( pool->statistics().idle == 0 );
         TEST_ASSERT( pool->execute( "SELECT 42" ).as< int >() == 42 );
      };
      check_start_failure( []( const auto& tr ) { tao::pq::table_reader reader( tr, "COPY (SELECT 1) TO STDOUT" ); } );
      check_start_failure( []( const auto& tr ) { tao::pq::table_writer writer( tr, "COPY tao_table_reader_test FROM STDIN" ); } );

      {
         const auto result = connection->execute( "VALUES ('first'), ('second')" );
         const auto views = result.as_container< std::vector< std::string_view > >();
         tao::pq::table_reader reader( connection->direct(), "COPY (VALUES ('first'), ('second')) TO STDOUT" );
         const auto names = reader.as_container< std::vector< std::string > >();
         TEST_ASSERT( names.size() == 2 );
         TEST_ASSERT( views.size() == 2 );
         TEST_ASSERT( names.front() == views.front() );
         TEST_ASSERT( names.back() == views.back() );
      }

      {
         tao::pq::table_reader reader( connection->direct(), "COPY (VALUES ('first'), ('second'), ('skip'), ('last')) TO STDOUT" );
         const auto& view = reader;
         static_assert( std::same_as< decltype( reader.get_raw_data() ), std::string_view > );
         static_assert( std::same_as< decltype( reader.parse_row() ), bool > );
         static_assert( std::same_as< decltype( view.has_row() ), bool > );
         static_assert( std::same_as< decltype( view.row().fields() ), std::span< const char* const > > );
         static_assert( noexcept( view.has_row() ) );
         static_assert( !noexcept( reader.parse_row() ) );
         const std::string encoded( reader.get_raw_data() );
         TEST_ASSERT( !view.has_row() );
         expect_exception< std::logic_error >( [ & ] { std::ignore = view.row(); } );
         TEST_ASSERT( reader.parse_row() );
         TEST_ASSERT( view.has_row() );
         const auto fields = view.row().fields();
         TEST_ASSERT( fields.size() == 1 );
         TEST_ASSERT( fields.front() == reader.row().get( 0 ) );
         const std::string decoded( fields.front() );
         TEST_ASSERT( reader.get_raw_data() == "second\n" );
         TEST_ASSERT( !reader.has_row() );
         TEST_ASSERT( reader.parse_row() );
         TEST_ASSERT( reader.row().as< std::string_view >() == "second" );
         // get_row() advances even when the previous raw line was never parsed.
         TEST_ASSERT( reader.get_raw_data() == "skip\n" );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().as< std::string_view >() == "last" );
         TEST_ASSERT( reader.get_raw_data().empty() );
         TEST_ASSERT( !view.has_row() );
         TEST_ASSERT( encoded == "first\n" );
         TEST_ASSERT( decoded == "first" );
         TEST_ASSERT( !reader.parse_row() );
         TEST_ASSERT( !reader.get_row() );
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }

      {
         tao::pq::table_reader reader( connection->direct(), "COPY (VALUES ('plain', E'a\\nb\\tc\\\\d', '', NULL), (NULL, 'next', 'row', 'last')) TO STDOUT" );
         TEST_ASSERT( reader.columns() == 4 );
         TEST_ASSERT( !reader.has_row() );
         TEST_ASSERT( !reader.parse_row() );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().get< std::string_view >( 0 ) == "plain" );
         TEST_ASSERT( reader.row().get< std::string_view >( 1 ) == "a\nb\tc\\d" );
         TEST_ASSERT( reader.row().get< std::string_view >( 2 ).empty() );
         TEST_ASSERT( reader.row().is_null( 3 ) );
         TEST_ASSERT( reader.parse_row() );
         const auto fields = reader.row().fields();
         TEST_ASSERT( fields.size() == reader.columns() );
         TEST_ASSERT( std::string_view( fields[ 0 ] ) == "plain" );
         TEST_ASSERT( std::string_view( fields[ 1 ] ) == "a\nb\tc\\d" );
         TEST_ASSERT( std::string_view( fields[ 2 ] ).empty() );
         TEST_ASSERT( fields[ 3 ] == nullptr );
         const auto slice = reader.row().slice( 1, 3 ).slice( 1, 2 ).fields();
         TEST_ASSERT( slice.size() == 2 );
         TEST_ASSERT( slice.data() == fields.data() + 2 );
         TEST_ASSERT( reader.row().get< std::string_view >( 1 ) == "a\nb\tc\\d" );
         TEST_ASSERT( reader.get_raw_data() == "\\N\tnext\trow\tlast\n" );
         TEST_ASSERT( !reader.has_row() );
         TEST_ASSERT( reader.parse_row() );
         TEST_ASSERT( reader.row().fields().front() == nullptr );
         TEST_ASSERT( std::string_view( reader.row().fields().back() ) == "last" );
         TEST_ASSERT( reader.row().is_null( 0 ) );
         TEST_ASSERT( reader.row().get< std::string_view >( 3 ) == "last" );
         TEST_ASSERT( !reader.get_row() );
         TEST_ASSERT( !reader.has_row() );
      }

      {
         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT NULL, NULL, E'\\\\N', NULL) TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         const auto fields = reader.row().fields();
         TEST_ASSERT( fields.size() == 4 );
         TEST_ASSERT( fields[ 0 ] == nullptr );
         TEST_ASSERT( fields[ 1 ] == nullptr );
         TEST_ASSERT( std::string_view( fields[ 2 ] ) == "\\N" );
         TEST_ASSERT( fields[ 3 ] == nullptr );
         TEST_ASSERT( !reader.get_row() );
      }

      {
         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT FROM generate_series(1, 2)) TO STDOUT" );
         TEST_ASSERT( reader.columns() == 0 );
         TEST_ASSERT( !reader.has_row() );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.has_row() );
         TEST_ASSERT( reader.row().fields().empty() );
         TEST_ASSERT( reader.row().columns() == 0 );
         expect_exception< std::out_of_range >( [ & ] { std::ignore = reader.row().at( 0 ); } );
         expect_exception< std::out_of_range >( [ & ] { std::ignore = reader.row().slice( 0, 1 ); } );
         TEST_ASSERT( reader.parse_row() );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( !reader.get_row() );
         TEST_ASSERT( !reader.has_row() );
      }

      {
         // A non-default NULL marker produces an invalid escape after a valid first field.
         tao::pq::table_reader reader( connection->direct(), "COPY (VALUES (1, 'ok'), (2, NULL), (3, 'next')) TO STDOUT WITH (NULL E'\\\\q')" );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().get< int >( 0 ) == 1 );
         TEST_ASSERT( reader.get_raw_data() == "2\t\\q\n" );
         try {
            std::ignore = reader.parse_row();
            TEST_FAILED;
         }
         catch( const tao::pq::result_error& e ) {
            TEST_ASSERT( std::string_view( e.what() ).contains( "invalid COPY escape" ) );
         }
         expect_exception< std::logic_error >( [ & ] { std::ignore = reader.row(); } );
         TEST_ASSERT( !reader.has_row() );
         TEST_ASSERT( !reader.parse_row() );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().get< int >( 0 ) == 3 );
         TEST_ASSERT( reader.row().get< std::string_view >( 1 ) == "next" );
         TEST_ASSERT( !reader.get_row() );
      }

      {
         // A column count mismatch must never look like the end of COPY.
         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT 1, 2) TO STDOUT WITH (DELIMITER '|')" );
         try {
            std::ignore = reader.get_row();
            TEST_FAILED;
         }
         catch( const tao::pq::result_error& ) {
            TEST_ASSERT( !reader.has_row() );
            TEST_ASSERT( !reader.parse_row() );
         }
         TEST_ASSERT( !reader.get_row() );
      }

      // we use a table_writer to fill the table with 100.000 rows.
      {
         tao::pq::table_writer tw( connection->direct(), "COPY tao_table_reader_test ( a, b, c ) FROM STDIN" );
         for( unsigned n = 0; n < 100000; ++n ) {
            tw.insert( n, n / 100.0, "EUR" );
         }
         TEST_ASSERT_MESSAGE( "validate reported result size", tw.commit() == 100000 );
         TEST_ASSERT_MESSAGE( "validate actual result size", connection->execute( "SELECT COUNT(*) FROM tao_table_reader_test" ).as< std::size_t >() == 100000 );
      }

      {
         tao::pq::table_reader tr( connection->direct(), "COPY tao_table_reader_test ( a, b, c ) TO STDOUT" );
         TEST_THROWS( connection->direct() );

         std::size_t count = 0;
         for( const auto row : tr ) {
            for( const auto field : row ) {
               if( !field.is_null() ) {
                  ++count;
               }
            }
         }
         TEST_ASSERT_MESSAGE( "validate count", count == 300000 );
      }

      {
         const auto tr = connection->transaction();
         {
            tao::pq::table_reader reader( tr, "COPY tao_table_reader_test TO STDOUT" );
            TEST_ASSERT( reader.get_row() );
         }
         TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
         TEST_THROWS_MESSAGE( "row conversion unwinds COPY", {
            tao::pq::table_reader reader( tr, "COPY (SELECT 'bad' FROM generate_series(1,10)) TO STDOUT" );
            TEST_ASSERT( reader.get_row() );
            std::ignore = reader.row().as< int >();
         } );
         TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );
         tr->commit();
      }
      {
         tao::pq::table_reader reader( connection->direct(), "COPY tao_table_reader_test TO STDOUT" );
         TEST_ASSERT( reader.get_row() );
         reader.cancel();
         check_finished_reader( reader );
         reader.cancel();
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }
      {
         tao::pq::table_reader reader( connection->direct(), "COPY (SELECT 10 / i FROM generate_series(1,0,-1) i) TO STDOUT" );
         try {
            std::ignore = reader.as_container< std::vector< int > >();
            TEST_FAILED;
         }
         catch( const tao::pq::division_by_zero& e ) {
            TEST_ASSERT( e.sqlstate == "22012" );
            TEST_ASSERT( e.diagnostics.message_primary );
         }
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }
      {
         const auto c = tao::pq::connection::create( tao::pq::internal::test_database() );
         {
            tao::pq::table_reader reader( c->direct(), "COPY (SELECT 1) TO STDOUT" );
            const auto log = std::make_shared< tao::pq::log >();
            log->connection.get_result.before = []( auto&, auto ) { throw std::runtime_error( "logging failed" ); };
            c->set_log_handler( log );
         }
         TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );
         {
            tao::pq::table_reader reader( c->direct(), "COPY tao_table_reader_test TO STDOUT" );
            c->set_poll_callback( []( auto, auto ) { return tao::pq::poll::status::timeout; } );
         }
         TEST_ASSERT( !c->is_open() );
      }

      TEST_THROWS( tao::pq::table_reader( connection->direct(), "SELECT 42" ) );
      TEST_THROWS( tao::pq::table_reader( connection->direct(), "" ) );
      TEST_THROWS( tao::pq::table_reader( connection->direct(), "COPY tao_table_reader_test ( a, b, c, d ) TO STDOUT" ) );
      TEST_THROWS( tao::pq::table_reader( connection->direct(), "COPY tao_table_reader_test ( a, b, c ) FROM STDIN" ) );

      TEST_THROWS( connection->execute( "COPY tao_table_reader_test ( a, b, c ) TO STDOUT" ) );

      connection->execute( "DROP TABLE IF EXISTS tao_table_reader_test" );
      connection->execute( "CREATE TABLE tao_table_reader_test ( a BYTEA )" );
      {
         tao::pq::table_writer tw( connection->direct(), "COPY tao_table_reader_test ( a ) FROM STDIN" );
         tw.insert( tao::pq::to_binary_view( "1" ) );
         tw.insert( tao::pq::binary_view() );
         tw.insert( tao::pq::null );
         tw.insert( tao::pq::to_binary_view( "F\"O\\O" ) );
         tw.insert( tao::pq::to_binary_view( "NU\0LL" ) );
         TEST_ASSERT( tw.commit() == 5 );

         tao::pq::table_reader tr( connection->direct(), "COPY tao_table_reader_test ( a ) TO STDOUT" );
         const auto result = tr.as_container< std::vector< std::optional< tao::pq::binary > > >();
         TEST_ASSERT( result.size() == 5 );
         TEST_ASSERT( tao::pq::internal::compare( result[ 0 ].value(), tao::pq::to_binary_view( "1" ) ) );
         TEST_ASSERT( tao::pq::internal::compare( result[ 1 ].value(), tao::pq::binary_view() ) );
         TEST_ASSERT( !result[ 2 ] );
         TEST_ASSERT( tao::pq::internal::compare( result[ 3 ].value(), tao::pq::to_binary_view( "F\"O\\O" ) ) );
         TEST_ASSERT( tao::pq::internal::compare( result[ 4 ].value(), tao::pq::to_binary_view( "NU\0LL" ) ) );
      }

      connection->execute( "DROP TABLE IF EXISTS tao_table_reader_test" );
      connection->execute( "CREATE TABLE tao_table_reader_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );
      connection->execute( "INSERT INTO tao_table_reader_test VALUES( $1, $2, $3 )", 1, 1.234567, "A\bB\fC\"D'E\n\rF\tGH\vI\\J" );
      connection->execute( "INSERT INTO tao_table_reader_test VALUES( $1, $2, $3 )", 2, tao::pq::null, tao::pq::null );
      connection->execute( "INSERT INTO tao_table_reader_test VALUES( $1, $2, $3 )", 3, 42, "FOO" );

      {
         tao::pq::table_reader tr( connection->direct(), "COPY tao_table_reader_test ( a, b, c ) TO STDOUT" );
         TEST_ASSERT( tr.columns() == 3 );
         {
            TEST_ASSERT( tr.get_row() );
            const auto row = tr.row();
            auto [ a, b, c ] = row.as< std::tuple< int, std::optional< double >, std::optional< std::string_view > > >();
            TEST_ASSERT( a == 1 );
            TEST_ASSERT( b == 1.234567 );
            TEST_ASSERT( c == "A\bB\fC\"D'E\n\rF\tGH\vI\\J" );

            TEST_ASSERT( row.at( 0 ).as< int >() == 1 );
            TEST_ASSERT( !row[ 1 ].is_null() );
            TEST_ASSERT( row[ 1 ].get() == std::string_view( "1.234567" ) );
            TEST_ASSERT( row[ 1 ].optional< double >() == 1.234567 );
            TEST_THROWS( row.at( 3 ) );
            TEST_THROWS( row.slice( 0, 0 ) );
            TEST_THROWS( row.slice( 1, 0 ) );
            TEST_THROWS( row.slice( 0, 4 ) );
            TEST_THROWS( row.as< std::tuple< int, std::optional< double > > >() );
            TEST_THROWS( row.as< std::tuple< int, std::optional< double >, std::optional< std::string_view >, std::optional< std::string_view > > >() );
         }
         {
            TEST_ASSERT( tr.get_row() );
            auto [ a, b, c ] = tr.row().as< std::tuple< int, std::optional< double >, std::optional< std::string_view > > >();
            TEST_ASSERT( a == 2 );
            TEST_ASSERT( !b );
            TEST_ASSERT( !c );
            TEST_THROWS( tr.row().as< std::tuple< int, double, std::string_view > >() );
         }
         PQclear( PQexec( connection->underlying_raw_ptr(), "SELECT 42" ) );
         int result = 0;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.get_copy_data.result = [ &result ]( auto&, int r ) { result = r; };
         connection->set_log_handler( log );
         TEST_THROWS( tr.get_row() );
         TEST_ASSERT( result == -2 );
         connection->reset_log_handler();
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
