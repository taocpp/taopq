// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <utility>
#include <vector>

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/parameter_types.hpp"
#include "utils/run.hpp"

#include <tao/pq.hpp>

namespace
{
   template< typename... As >
   concept can_insert = requires( tao::pq::table_writer& writer, As&&... as ) {
      writer.insert( std::forward< As >( as )... );
   };

   static_assert( can_insert< int > );
   static_assert( can_insert< int, const std::string&, std::optional< double > > );
   static_assert( can_insert< std::tuple< int, std::string > > );
   static_assert( !can_insert<> );
   static_assert( !can_insert< tao::pq::parameter > );
   static_assert( !can_insert< tao::pq::parameter& > );
   static_assert( !can_insert< int, const tao::pq::parameter&, int > );

   template< typename T >
   concept can_insert_raw = requires( tao::pq::table_writer& writer, T&& data ) {
      writer.insert_raw( std::forward< T >( data ) );
   };

   static_assert( can_insert_raw< std::string > );
   static_assert( can_insert_raw< std::string_view > );
   static_assert( can_insert_raw< char* > );
   static_assert( can_insert_raw< const char ( & )[ 4 ] > );
   static_assert( can_insert_raw< tao::pq::binary > );
   static_assert( can_insert_raw< tao::pq::binary_view > );
   static_assert( !can_insert_raw< std::nullptr_t > );
   static_assert( !can_insert_raw< volatile char* > );
   static_assert( !can_insert_raw< const char ( & )[] > );

   struct copy_format_failure
   {};

   struct zero_columns
   {};

   template< typename Exception >
   void expect_exception( const auto& operation, const std::string_view detail = {} )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
         TEST_ASSERT( std::string_view( e.what() ).contains( detail ) );
      }
   }

   void check_blocked( tao::pq::table_writer& writer )
   {
      bool converted = false;
      expect_exception< std::logic_error >( [ & ] { writer.insert( example::conversion_probe{ converted } ); } );
      TEST_ASSERT( !converted );
      expect_exception< std::logic_error >( [ & ] { writer.insert_raw( "nested\n" ); } );
      const char* missing = nullptr;
      expect_exception< std::logic_error >( [ & ] { writer.insert_raw( missing ); } );
      expect_exception< std::logic_error >( [ & ] { writer.insert_raw( tao::pq::binary_view{} ); } );
      expect_exception< std::logic_error >( [ & ] { std::ignore = writer.commit(); } );
   }

   struct recursive_conversion
   {
      tao::pq::table_writer& writer;
      bool& rejected;

      [[nodiscard]] auto to_taopq() const -> int
      {
         // An unconditional TEST_FAILED after insert_raw() triggers MSVC C4702 in the traits constructor.
         try {
            writer.insert_raw( "nested\n" );
            return 42;
         }
         catch( const std::logic_error& ) {
            rejected = true;
            throw;
         }
      }
   };

   struct recursive_serialization
   {
      tao::pq::table_writer& writer;
   };

   struct buffer_probe
   {
      std::size_t& capacity;
   };

}  // namespace

template<>
struct tao::pq::parameter_traits< zero_columns >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( zero_columns )
      : tao::pq::parameter_traits< int >( 0 )
   {}

   static constexpr std::size_t columns = 0;
};

static_assert( !tao::pq::parameter_type_direct< zero_columns > );
static_assert( !can_insert< zero_columns > );
static_assert( !can_insert< int, zero_columns > );

template<>
struct tao::pq::parameter_traits< recursive_serialization >
   : tao::pq::parameter_traits< int >
{
   tao::pq::table_writer& writer;

   explicit parameter_traits( const recursive_serialization& input )
      : tao::pq::parameter_traits< int >( 42 ),
        writer( input.writer )
   {}

   template< std::size_t I >
   void copy_to( std::string& data ) const
   {
      data += "first";
      check_blocked( writer );
      data += "second";
   }
};

template<>
struct tao::pq::parameter_traits< buffer_probe >
   : tao::pq::parameter_traits< std::string_view >
{
   std::size_t& capacity;

   explicit parameter_traits( const buffer_probe& probe )
      : tao::pq::parameter_traits< std::string_view >( std::string_view( "partial" ) ),
        capacity( probe.capacity )
   {}

   template< std::size_t I >
   void copy_to( std::string& data ) const
   {
      capacity = data.capacity();
      data += "partial";
      throw copy_format_failure{};
   }
};

namespace
{
   constexpr std::size_t chunk_size = 1024 * 1024;

   void test_copy_chunks( const std::shared_ptr< tao::pq::connection >& connection )
   {
      connection->execute( "CREATE TEMP TABLE copy_chunks ( value TEXT )" );
      tao::pq::table_writer writer( connection->direct(), "COPY copy_chunks FROM STDIN" );
      std::vector< std::size_t > accepted;
      std::size_t requested = 0;
      std::size_t queued = 0;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.put_copy_data.before = [ & ]( auto&, const std::size_t size ) {
         check_blocked( writer );
         expect_exception< std::logic_error >( [ & ] { writer.abort(); } );
         TEST_ASSERT( ( size > 0 ) && ( size <= chunk_size ) );
         requested = size;
      };
      log->connection.put_copy_data.result = [ & ]( auto&, const int result ) {
         if( result == 1 ) {
            queued += requested;
            TEST_ASSERT( queued <= chunk_size );
            accepted.push_back( requested );
         }
      };
      log->connection.flush.result = [ & ]( const auto&, const int result ) {
         if( result == 0 ) {
            queued = 0;
         }
      };
      connection->set_log_handler( log );

      const std::string exact( chunk_size - 1, 'a' );
      const std::string split( chunk_size, 'b' );
      const std::string large = std::string( chunk_size - 1, 'c' ) + '\t' + std::string( chunk_size, 'd' );
      writer.insert_raw( {} );
      writer.insert_raw( tao::pq::binary_view{} );
      writer.insert_raw( "\n" );
      writer.insert_raw( exact + '\n' );
      writer.insert_raw( split + '\n' );
      writer.insert( large );  // The escape sequence for the tab crosses a chunk boundary.
      TEST_ASSERT( writer.commit() == 4 );
      connection->reset_log_handler();
      TEST_ASSERT( accepted == std::vector< std::size_t >{ 1, chunk_size, chunk_size, 1, chunk_size, chunk_size, 2 } );

      const auto rows = connection->execute( "SELECT value FROM copy_chunks ORDER BY octet_length(value)" );
      TEST_ASSERT( rows[ 0 ].as< std::string_view >().empty() );
      TEST_ASSERT( rows[ 1 ].as< std::string_view >() == exact );
      TEST_ASSERT( rows[ 2 ].as< std::string_view >() == split );
      TEST_ASSERT( rows[ 3 ].as< std::string_view >() == large );
   }

   void test_writer_callbacks( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_callbacks (value text)" );
      const auto sql = "COPY writer_callbacks FROM STDIN";
      for( const bool commit : { true, false } ) {
         bool ended = false;
         bool polled = false;
         {
            tao::pq::table_writer writer( c.direct(), sql );
            bool rejected = false;
            expect_exception< std::logic_error >( [ & ] { writer.insert( recursive_conversion{ writer, rejected } ); } );
            TEST_ASSERT( rejected );
            writer.insert( recursive_serialization{ writer } );
            const auto log = std::make_shared< tao::pq::log >();
            log->connection.put_copy_end.before = [ & ]( const auto&, bool abort ) {
               TEST_ASSERT( abort != commit );
               check_blocked( writer );
               expect_exception< std::logic_error >( [ & ] { writer.abort(); } );
               ended = true;
            };
            c.set_log_handler( log );
            c.set_poll_callback( [ &, poll = c.poll_callback() ]( auto interest, auto timeout ) {
               check_blocked( writer );
               polled = true;
               return poll( interest, timeout );
            } );
            if( commit ) {
               TEST_ASSERT( writer.commit() == 1 );
               writer.abort();
               check_blocked( writer );
            }
         }
         c.reset_log_handler();
         c.reset_poll_callback();
         TEST_ASSERT( ended && polled );
      }
      TEST_ASSERT( c.execute( "SELECT value FROM writer_callbacks" ).as< std::string >() == "firstsecond" );
   }

   void test_abort_deadline( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_deadline (value text)" );
      const auto sql = "COPY writer_deadline FROM STDIN";
      tao::pq::table_writer writer( c.direct(), sql );
      const auto log = std::make_shared< tao::pq::log >();
      // Force a failed write, then restore COPY mode so the abort can reach get_result().
      log->connection.put_copy_data.before = [ & ]( const auto&, std::size_t ) {
         c.reset_timeout();
         PQclear( PQexec( c.underlying_raw_ptr(), "SELECT 1" ) );
      };
      log->connection.put_copy_data.result = [ & ]( const auto&, int result ) {
         TEST_ASSERT( result == -1 );
         PQclear( PQexec( c.underlying_raw_ptr(), sql ) );
      };
      int results = 0;
      log->connection.get_result.before = [ & ]( const auto&, auto end ) {
         TEST_ASSERT( end == std::chrono::steady_clock::time_point::max() );
         check_blocked( writer );
         ++results;
      };
      c.set_log_handler( log );
      c.set_timeout( std::chrono::milliseconds::max() );
      try {
         writer.insert( 42 );
         TEST_FAILED;
      }
      catch( const tao::pq::error& e ) {
         TEST_ASSERT( std::string_view( e.what() ).contains( "PQputCopyData" ) );
      }
      c.reset_log_handler();
      TEST_ASSERT( !c.timeout() && ( results == 2 ) );
      check_blocked( writer );
      TEST_ASSERT( c.execute( "SELECT value FROM writer_deadline" ).empty() );
   }

   void test_copy_start( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_start (value integer)" );
      const auto reject = []( const auto& tr, const std::string_view detail ) {
         bool converted = false;
         expect_exception< std::logic_error >( [ & ] { tao::pq::table_writer writer( tr, "COPY writer_start FROM STDIN", example::conversion_probe{ converted } ); }, detail );
         TEST_ASSERT( !converted );
         expect_exception< std::logic_error >( [ & ] { tao::pq::table_reader reader( tr, "COPY writer_start TO STDOUT", example::conversion_probe{ converted } ); }, detail );
         TEST_ASSERT( !converted );
      };
      const auto direct = c.direct();
      direct->send( "SELECT 42" );
      reject( direct, "cannot start COPY because results are pending" );
      TEST_ASSERT( direct->get_result().as< int >() == 42 );
      const auto pl = direct->pipeline();
      reject( direct, "finish the current pipeline before using its parent transaction" );
      pl->finish();
      direct->execute( "BEGIN" );
      tao::pq::table_writer writer( direct, "COPY writer_start FROM STDIN" );
      TEST_ASSERT( writer.commit() == 0 );
      direct->execute( "ROLLBACK" );
      direct->commit();

      const auto tr = c.transaction();
      TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
      reject( tr, "cannot start COPY because the database transaction is aborted" );
      tr->rollback();
      const auto ended = c.transaction();
      ended->execute( "ROLLBACK" );
      reject( ended, "cannot start COPY because no database transaction is active" );
      TEST_ASSERT( c.is_idle() );
   }

   void test_copy_columns( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_columns (a integer, b text, omitted integer DEFAULT 7)" );
      tao::pq::table_writer writer( c.direct(), "COPY writer_columns (a, b) FROM STDIN" );
      TEST_ASSERT( writer.columns() == 2 );
      bool converted = false;
      expect_exception< std::invalid_argument >( [ & ] { writer.insert( example::conversion_probe{ converted } ); } );
      TEST_ASSERT( !converted );
      expect_exception< std::invalid_argument >( [ & ] { writer.insert( std::tuple( 1, "extra" ), example::conversion_probe{ converted } ); } );
      TEST_ASSERT( !converted );
      writer.insert( std::tuple( example::conversion_probe{ converted }, "ok" ) );
      TEST_ASSERT( converted );
      TEST_ASSERT( writer.commit() == 1 );
      TEST_ASSERT( writer.columns() == 2 );
      check_blocked( writer );
      TEST_ASSERT( c.execute( "SELECT a FROM writer_columns WHERE b = 'ok' AND omitted = 7" ).as< int >() == 42 );

      c.execute( "CREATE TEMP TABLE writer_empty ()" );
      tao::pq::table_writer empty( c.direct(), "COPY writer_empty FROM STDIN" );
      TEST_ASSERT( empty.columns() == 0 );
      expect_exception< std::invalid_argument >( [ & ] { empty.insert( 1 ); } );
      empty.insert_raw( "\n" );
      TEST_ASSERT( empty.commit() == 1 );
   }

   void test_raw_input( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_raw (value text)" );
      tao::pq::table_writer writer( c.direct(), "COPY writer_raw FROM STDIN" );
      const char* missing = nullptr;
      char incomplete[] = { 'x', 'y' };
      const char unterminated[] = { 'a', 'b' };
      expect_exception< std::invalid_argument >( [ & ] { writer.insert_raw( missing ); } );
      expect_exception< std::invalid_argument >( [ & ] { writer.insert_raw( incomplete ); } );
      expect_exception< std::invalid_argument >( [ & ] { writer.insert_raw( unterminated ); } );
      expect_exception< std::invalid_argument >( [ & ] { writer.insert_raw( "truncated\0suffix" ); } );
      char padded[ 12 ] = "ok\0unused";
      writer.insert_raw( padded );
      writer.insert_raw( std::string_view( incomplete, sizeof( incomplete ) ) );
      const char* newline = "\n";
      writer.insert_raw( newline );
      TEST_ASSERT( writer.commit() == 1 );
      TEST_ASSERT( c.execute( "SELECT value FROM writer_raw" ).as< std::string >() == "okxy" );
   }

   void test_savepoint_recovery( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_recovery (id integer)" );
      const auto tr = c.transaction();
      tr->execute( "INSERT INTO writer_recovery VALUES (42)" );
      const auto child = tr->subtransaction();
      tao::pq::table_writer failed( child, "COPY writer_recovery FROM STDIN" );
      failed.insert_raw( "1\ninvalid\n" );
      expect_exception< tao::pq::invalid_text_representation >( [ & ] { std::ignore = failed.commit(); } );
      TEST_ASSERT( c.transaction_status() == tao::pq::transaction_status::error );
      child->rollback();
      TEST_ASSERT( tr->execute( "SELECT id FROM writer_recovery" ).as< int >() == 42 );

      // PostgreSQL reports only the rows that passed the COPY filter.
      constexpr auto sql = "COPY writer_recovery FROM STDIN WHERE id > 0";
      tao::pq::table_writer writer( tr, sql );
      writer.insert( -1 );
      writer.insert( 0 );
      writer.insert( 1 );
      TEST_ASSERT( writer.commit() == 1 );
      tao::pq::table_writer filtered( tr, sql );
      filtered.insert( 0 );
      TEST_ASSERT( filtered.commit() == 0 );
      tr->commit();
      TEST_ASSERT( c.execute( "SELECT id FROM writer_recovery ORDER BY id" ).as_container< std::vector< int > >() == std::vector< int >{ 1, 42 } );
   }

   void test_deferred_constraint( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_deferred (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      const auto tr = c.transaction();
      tao::pq::table_writer writer( tr, "COPY writer_deferred FROM STDIN" );
      writer.insert( 1 );
      writer.insert( 1 );
      TEST_ASSERT( writer.commit() == 2 );
      expect_exception< tao::pq::unique_violation >( [ & ] { tr->commit(); } );
      TEST_ASSERT( c.execute( "SELECT * FROM writer_deferred" ).empty() );
   }

   void test_abort( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_abort (value integer)" );
      const auto sql = "COPY writer_abort FROM STDIN";
      const auto tr = c.transaction();
      tao::pq::table_writer writer( tr, sql );
      writer.insert( 42 );
      const auto log = std::make_shared< tao::pq::log >();
      int calls = 0;
      log->connection.put_copy_end.before = [ & ]( const auto&, bool abort ) {
         TEST_ASSERT( abort );
         expect_exception< std::logic_error >( [ & ] { writer.abort(); } );
         check_blocked( writer );
         ++calls;
      };
      c.set_log_handler( log );
      writer.abort();
      writer.abort();
      c.reset_log_handler();
      TEST_ASSERT( calls == 1 );
      check_blocked( writer );
      TEST_ASSERT( c.transaction_status() == tao::pq::transaction_status::error );
      tr->rollback();
      TEST_ASSERT( c.execute( "SELECT value FROM writer_abort" ).empty() );

      tao::pq::table_writer invalid( c.direct(), sql );
      invalid.insert_raw( "invalid\n" );
      expect_exception< tao::pq::invalid_text_representation >( [ & ] { invalid.abort(); } );
      invalid.abort();
      check_blocked( invalid );
      TEST_ASSERT( c.execute( "SELECT value FROM writer_abort" ).empty() );
   }

   void test_binary_copy( tao::pq::connection& c )
   {
      tao::pq::table_reader reader( c.direct(), "COPY (SELECT 42) TO STDOUT WITH (FORMAT binary)" );
      std::string bytes;
      for( auto chunk = reader.get_raw_data(); !chunk.empty(); chunk = reader.get_raw_data() ) {
         bytes.append( chunk );
      }
      c.execute( "CREATE TEMP TABLE writer_binary (value integer)" );
      tao::pq::table_writer writer( c.direct(), "COPY writer_binary FROM STDIN WITH (FORMAT binary)" );
      TEST_ASSERT( writer.columns() == 1 );
      bool converted = false;
      expect_exception< std::logic_error >( [ & ] { writer.insert( example::conversion_probe{ converted } ); }, "binary COPY, use insert_raw()" );
      TEST_ASSERT( !converted );
      const auto data = tao::pq::to_binary_view( bytes );
      TEST_ASSERT( data.size() > 12 );
      writer.insert_raw( data.first( 8 ) );
      writer.insert_raw( std::string_view( bytes ).substr( 8, 4 ) );
      writer.insert_raw( tao::pq::to_binary( data.subspan( 12 ) ) );
      TEST_ASSERT( writer.commit() == 1 );
      TEST_ASSERT( c.execute( "SELECT value FROM writer_binary" ).as< int >() == 42 );
   }

   void test_unexpected_response( tao::pq::connection& c )
   {
      c.execute( "CREATE TEMP TABLE writer_tag (value integer)" );
      bool injected = false;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.get_result.before = [ & ]( const auto&, auto ) {
         if( !injected ) {
            // Substitute a successful command with its own affected-row count.
            auto* raw = c.underlying_raw_ptr();
            PQclear( PQgetResult( raw ) );
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "DELETE FROM writer_tag WHERE false" ) == 1 );
            injected = true;
         }
      };
      for( const bool commit : { true, false } ) {
         tao::pq::table_writer writer( c.direct(), "COPY writer_tag FROM STDIN" );
         writer.insert( 42 );
         injected = false;
         c.set_log_handler( log );
         if( commit ) {
            expect_exception< tao::pq::result_error >( [ & ] { std::ignore = writer.commit(); } );
         }
         else {
            expect_exception< tao::pq::result_error >( [ & ] { writer.abort(); } );
         }
         c.reset_log_handler();
         TEST_ASSERT( injected );
         check_blocked( writer );
      }
      TEST_ASSERT( c.execute( "SELECT value FROM writer_tag" ).as< int >() == 42 );
   }

   void run()
   {
      const auto connection = tao::pq::connection::create( tao::pq::internal::test_database() );
      test_copy_start( *connection );
      test_copy_columns( *connection );
      test_raw_input( *connection );
      test_savepoint_recovery( *connection );
      test_deferred_constraint( *connection );
      test_abort( *connection );
      test_binary_copy( *connection );
      test_unexpected_response( *connection );
      test_copy_chunks( connection );
      test_writer_callbacks( *connection );
      test_abort_deadline( *connection );
      connection->execute( "DROP TABLE IF EXISTS tao_table_writer_test" );
      connection->execute( "CREATE TABLE tao_table_writer_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );

      {
         const auto tr = connection->transaction();
         tao::pq::table_writer writer( tr, "COPY tao_table_writer_test ( a, c ) FROM STDIN" );
         const std::string large( 4096, 'x' );
         writer.insert( 1, large );
         std::size_t capacity = 0;
         try {
            writer.insert( 2, buffer_probe{ capacity } );
            TEST_FAILED;
         }
         catch( const copy_format_failure& ) {
         }
         TEST_ASSERT( capacity >= large.size() );
         writer.insert( 3, "short" );
         writer.insert_raw( "4\traw\n" );
         writer.insert( 5, "" );
         TEST_ASSERT( writer.commit() == 4 );
         const auto rows = tr->execute( "SELECT c FROM tao_table_writer_test ORDER BY a" );
         TEST_ASSERT( rows[ 0 ].as< std::string >() == large );
         TEST_ASSERT( rows[ 1 ].as< std::string >() == "short" );
         TEST_ASSERT( rows[ 2 ].as< std::string >() == "raw" );
         TEST_ASSERT( rows[ 3 ].as< std::string >().empty() );
         tr->rollback();
      }

      tao::pq::table_writer tw( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
      TEST_THROWS( connection->direct() );
      for( unsigned n = 0; n < 100000; ++n ) {
         tw.insert( n, n + 23.45, "EUR" );
      }

      tw.insert( std::tuple( 123456, tao::pq::null, "EUR\nUSD\"FOO\\BAR" ) );

      TEST_ASSERT_MESSAGE( "validate reported result size", tw.commit() == 100001 );
      TEST_ASSERT_MESSAGE( "validate actual result size", connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 100001 );

      {
         const auto [ a, b, c ] = connection->execute( "SELECT a, b, c FROM tao_table_writer_test WHERE b IS NULL" ).as< std::tuple< unsigned, std::optional< double >, std::optional< std::string > > >();

         TEST_ASSERT_MESSAGE( "checking 'a' value", a == 123456 );
         TEST_ASSERT_MESSAGE( "checking 'b' value", !b );
         TEST_ASSERT_MESSAGE( "checking 'c' value", c == "EUR\nUSD\"FOO\\BAR" );
      }

      {
         const auto tr = connection->transaction();
         tao::pq::table_writer writer( tr, "COPY tao_table_writer_test ( a ) FROM STDIN" );
         writer.insert_raw( "invalid integer\n" );
         TEST_THROWS( writer.commit() );
         TEST_THROWS( writer.commit() );
         TEST_THROWS( writer.insert( 42 ) );
         tr->rollback();
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }

      TEST_THROWS( tao::pq::table_writer( connection->direct(), "SELECT 42" ) );
      TEST_THROWS( tao::pq::table_writer( connection->direct(), "" ) );
      TEST_THROWS( tao::pq::table_writer( connection->direct(), "COPY tao_table_writer_test ( a, b, c, d ) FROM STDIN" ) );
      TEST_THROWS( tao::pq::table_writer( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) TO STDOUT" ) );

      TEST_THROWS( connection->execute( "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" ) );

      TEST_THROWS_MESSAGE( "mixed usage test #1", {
         const auto tr = connection->direct();
         const tao::pq::table_writer tw2( tr, "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tr->execute( "SELECT 42" );
      } );

      TEST_THROWS_MESSAGE( "mixed usage test #2", {
         const auto tr = connection->transaction();
         const tao::pq::table_writer tw2( tr, "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tr->execute( "SELECT 42" );
      } );

      connection->execute( "DROP TABLE tao_table_writer_test" );
      connection->execute( "CREATE TABLE tao_table_writer_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tw2.insert_raw( "1\t0\tXXX\n" );
         tw2.commit();
      }
      TEST_ASSERT( connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 1 );
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tw2.insert_raw( "2\t0\tXXX\n" );
      }
      TEST_ASSERT( connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 1 );

      connection->execute( "DROP TABLE tao_table_writer_test" );
      connection->execute( "CREATE TABLE tao_table_writer_test ( a INTEGER NOT NULL, b DOUBLE PRECISION, c TEXT )" );
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         tw2.insert_raw( "3\t0\tXXX\n" );
         PQclear( PQexec( connection->underlying_raw_ptr(), "SELECT 42" ) );
         TEST_THROWS( tw2.commit() );
      }
      {
         tao::pq::table_writer tw2( connection->direct(), "COPY tao_table_writer_test ( a, b, c ) FROM STDIN" );
         std::vector< int > results;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.put_copy_data.result = [ & ]( auto&, int r ) {
            if( r != 0 ) {
               results.push_back( r );
            }
            if( r == 1 ) {
               // Force COPY to end after the first chunk so the second write fails.
               PQclear( PQexec( connection->underlying_raw_ptr(), "SELECT 42" ) );
            }
         };
         connection->set_log_handler( log );
         TEST_THROWS( tw2.insert_raw( "4\t0\t" + std::string( chunk_size, 'x' ) + '\n' ) );
         connection->reset_log_handler();
         TEST_ASSERT( results == std::vector< int >{ 1, -1 } );
         TEST_THROWS( tw2.insert_raw( "5\t0\tXXX\n" ) );
         try {
            std::ignore = tw2.commit();
            TEST_FAILED;
         }
         catch( const std::logic_error& ) {
            // The writer is already finished, so commit cannot send a COPY end marker.
         }
      }
      TEST_ASSERT( connection->execute( "SELECT COUNT(*) FROM tao_table_writer_test" ).as< std::size_t >() == 0 );

      connection->execute( "DROP TABLE tao_table_writer_test" );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
