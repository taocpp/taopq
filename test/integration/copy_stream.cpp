// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

namespace
{
   thread_local std::function< void() > on_conversion;

   struct converted_text
   {
      std::string text;
   };
}  // namespace

template<>
struct tao::pq::result_traits< converted_text >
{
   static constexpr bool self_contained = true;

   static auto from( const char* value ) -> converted_text
   {
      if( on_conversion ) {
         on_conversion();
      }
      return { value };
   }

   static auto null() -> converted_text
   {
      if( on_conversion ) {
         on_conversion();
      }
      return { "missing" };
   }
};

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;
   using internal::expect;

   static_assert( self_contained_result_type< converted_text > );
   static_assert( internal::valid_attempt< nonblocking_table_reader > );
   static_assert( internal::valid_attempt< nonblocking_table_writer > );

   template< typename Exception = std::logic_error >
   void expect_copy_error( const std::string_view detail, const auto& operation )
   {
      try {
         (void)operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
         TEST_ASSERT( std::string_view( e.what() ).contains( detail ) );
      }
   }

   void inactive( auto& attempt )
   {
      expect( [ & ] { return attempt.poll(); } );
      expect( [ & ] { return attempt.interest(); } );
      expect( [ & ] { return attempt.make_cancel_handle(); } );
   }

   void forbid_wait( connection& c )
   {
      c.set_timeout( std::chrono::milliseconds::zero() );
      c.set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
   }

   template< typename... Ts >
   concept can_insert = requires( nonblocking_table_writer& w, Ts&&... args ) { w.insert( std::forward< Ts >( args )... ); };

   static_assert( can_insert< int, std::string > );
   static_assert( !can_insert<> && !can_insert< parameter > );
   static_assert( std::is_same_v< decltype( std::declval< nonblocking_table_reader& >().try_get_raw_data() ), std::optional< std::string_view > > );

   void wait_ready( const auto& op, const pg_usec_time_t deadline )
   {
      const auto interest = op.interest();
      TEST_ASSERT( interest.read );
      internal::wait_for_interest( interest, deadline );
   }

   void ready( auto& op )
   {
      internal::complete_attempt( op );
   }

   auto finish( nonblocking_table_writer& writer ) -> std::size_t
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         if( const auto count = writer.try_finish() ) {
            return *count;
         }
         wait_ready( writer, deadline );
      }
   }

   void abort_copy( nonblocking_table_writer& writer )
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !writer.try_abort() ) {
         wait_ready( writer, deadline );
      }
   }

   void drain( nonblocking_table_reader& reader )
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !reader.try_drain() ) {
         wait_ready( reader, deadline );
      }
   }

   auto next( nonblocking_table_reader& reader ) -> bool
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         const auto status = reader.try_get_row();
         if( status != copy_read_status::pending ) {
            return status == copy_read_status::row;
         }
         wait_ready( reader, deadline );
      }
   }

   auto raw( nonblocking_table_reader& reader ) -> std::string_view
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( true ) {
         if( const auto data = reader.try_get_raw_data() ) {
            return *data;
         }
         wait_ready( reader, deadline );
      }
   }

   void check_fields( const auto& source, const conversion_diagnostics& missing_field )
   {
      const auto slice = source.slice( 1, source.columns() - 1 );
      const auto missing = slice.at( 0 );
      static_assert( std::is_same_v< decltype( missing.size() ), std::size_t > );
      static_assert( std::is_same_v< decltype( missing.view() ), std::string_view > );
      TEST_ASSERT( slice.is_null( 0 ) && missing.is_null() && ( missing == null ) );
      TEST_ASSERT( missing.size() == 0 );
      TEST_ASSERT( !slice.template optional< const char* >( 0 ) );
      TEST_ASSERT( !missing.template optional< std::string_view >() );
      TEST_ASSERT( !missing.template optional< std::string >() );
      TEST_ASSERT( missing.template as< converted_text >().text == "missing" );

      const auto reject = [ & ]( const auto& operation ) {
         try {
            (void)operation();
         }
         catch( const conversion_error& e ) {
            TEST_ASSERT( e.diagnostics.row == missing_field.row );
            TEST_ASSERT( e.diagnostics.column == missing_field.column );
            TEST_ASSERT( e.diagnostics.column_name == missing_field.column_name );
            TEST_ASSERT( e.diagnostics.array_indices.empty() );
            return;
         }
         TEST_FAILED;
      };
      reject( [ & ] { return source.get( 1 ); } );
      reject( [ & ] { return slice.get( 0 ); } );
      reject( [ & ] { return slice.template get< const char* >( 0 ); } );
      reject( [ & ] { return missing.get(); } );
      reject( [ & ] { return missing.view(); } );
      reject( [ & ] { return missing.template as< std::string >(); } );
      reject( [ & ] { return missing.template as< std::string_view >(); } );
      reject( [ & ] { return missing.template as< oid >(); } );

      constexpr std::array< std::string_view, 7 > expected{ "", "NULL", "Hello", "\xc3\xa4", "a\tb", "a\nb", "\\N" };
      for( std::size_t i = 0; i < expected.size(); ++i ) {
         const auto f = slice.at( i + 1 );
         TEST_ASSERT( !f.is_null() && ( f.get() != nullptr ) );
         TEST_ASSERT( ( f.size() == expected[ i ].size() ) && ( f.view() == expected[ i ] ) );
         TEST_ASSERT( f.view().data() == slice.get( i + 1 ) );
         TEST_ASSERT( f.template as< const char* >() == f.get() );
         const auto view = f.template optional< std::string_view >();
         TEST_ASSERT( ( view == expected[ i ] ) && ( view->data() == f.get() ) );
         TEST_ASSERT( f.template optional< std::string >() == expected[ i ] );
      }
      expect< std::out_of_range >( [ & ] { return slice.get( slice.columns() ); } );
      expect< std::out_of_range >( [ & ] { return slice[ slice.columns() ].size(); } );
      expect< std::out_of_range >( [ & ] { return slice[ slice.columns() ].view(); } );
   }

   void check_copy_fields( const auto& reader )
   {
      const auto row = reader.row();
      check_fields( row, { .column = 1 } );
      const auto fields = row.slice( 1, 2 ).fields();
      TEST_ASSERT( fields.size() == 2 );
      TEST_ASSERT( fields[ 0 ] == nullptr );
      TEST_ASSERT( fields[ 1 ] == row[ 2 ].view().data() );
   }

   void check_null_access( connection& c )
   {
      const std::string sql = "SELECT i, NULL::text AS missing, '', 'NULL', 'Hello', chr(228), E'a\\tb', E'a\\nb', chr(92) || 'N' FROM generate_series(1, 2) i ORDER BY i";
      const auto result = c.execute( sql );
      check_fields( result[ 0 ], { .row = 0, .column = 1, .column_name = "missing" } );

      const auto copy = "COPY (" + sql + ") TO STDOUT";
      {
         table_reader reader( c.direct(), copy );
         TEST_ASSERT( reader.get_row() );
         check_copy_fields( reader );
         TEST_ASSERT( reader.get_row() && ( reader.row().get< int >( 0 ) == 2 ) );
         TEST_ASSERT( !reader.get_row() );
      }
      forbid_wait( c );
      auto reader = table_reader::start( c.direct(), copy );
      ready( reader );
      TEST_ASSERT( next( reader ) );
      check_copy_fields( reader );
      TEST_ASSERT( next( reader ) && ( reader.row().get< int >( 0 ) == 2 ) );
      TEST_ASSERT( !next( reader ) );
   }

   // Exercise both paths with one converter. An unconditional throw triggers MSVC C4702 in the traits constructor.
   struct copy_value
   {
      bool fail = true;

      auto to_taopq() const -> int
      {
         if( fail ) {
            throw std::runtime_error( "conversion failed" );
         }
         return 42;
      }
   };

   void check_manual_transaction( connection& c )
   {
      const auto tr = c.direct();
      tr->execute( "BEGIN" );
      expect< std::logic_error >( [ & ] { return tr->subtransaction(); } );
      auto reader = table_reader::start( tr, "COPY (SELECT 42) TO STDOUT" );
      expect_copy_error( "connection reserved by a nonblocking COPY transfer", [ & ] { c.consume_input(); } );
      ready( reader );
      TEST_ASSERT( next( reader ) && ( reader.row().get< int >( 0 ) == 42 ) );
      TEST_ASSERT( !next( reader ) );
      TEST_ASSERT( c.transaction_status() == transaction_status::in_transaction );
      tr->execute( "ROLLBACK" );
      TEST_ASSERT( c.is_idle() );
   }

   void check_expansion( connection& c )
   {
      c.execute( "CREATE TEMP TABLE copy_widths (id integer, value text, missing integer, tail integer)" );
      const auto sql = "COPY copy_widths FROM STDIN";
      const auto insert = []( auto& writer, const int id ) {
         expect< std::runtime_error >( [ & ] { writer.insert( id, std::pair( "unused", null ), copy_value{} ); } );
         writer.insert( id, std::pair( "a\tb\nc\\", null ), copy_value{ .fail = false } );
      };
      table_writer blocking( c.direct(), sql );
      insert( blocking, 1 );
      TEST_ASSERT( blocking.finish() == 1 );

      auto writer = table_writer::start( c.direct(), sql );
      ready( writer );
      insert( writer, 2 );
      TEST_ASSERT( finish( writer ) == 1 );

      const auto rows = c.execute( "SELECT * FROM copy_widths ORDER BY id" );
      TEST_ASSERT( rows.size() == 2 );
      for( std::size_t i = 0; i < rows.size(); ++i ) {
         const auto [ id, value, missing, tail ] = rows[ i ].as< std::tuple< std::size_t, std::string, std::optional< int >, int > >();
         TEST_ASSERT( ( id == ( i + 1 ) ) && ( value == "a\tb\nc\\" ) && !missing && ( tail == 42 ) );
      }
   }

   void check_statement_views( connection& c )
   {
      c.execute( "CREATE TEMP TABLE copy_views (id integer)" );
      forbid_wait( c );
      const auto tr = c.direct();
      std::string sql = "COPY copy_views FROM STDIN";
      auto writer = table_writer::start( tr, std::string_view( sql ) );
      sql = "COPY copy_views TO STDOUT!";
      ready( writer );
      writer.insert( 42 );
      TEST_ASSERT( finish( writer ) == 1 );

      auto reader = table_reader::start( tr, std::string_view( sql.data(), sql.size() - 1 ) );
      sql.clear();
      ready( reader );
      TEST_ASSERT( next( reader ) && ( reader.row().as< int >() == 42 ) );
      TEST_ASSERT( !next( reader ) );
   }

   void check_roundtrip( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_data (id integer, value text)" );
      const auto in = c.prepare( "input", "COPY nb_data FROM STDIN" );
      const auto out = c.prepare( "output", "COPY (SELECT * FROM nb_data ORDER BY id) TO STDOUT" );
      forbid_wait( c );
      const auto tr = complete_attempt( c.transaction_start() );
      const auto child = complete_attempt( tr->subtransaction_start() );
      auto start = table_writer::start( child, in );
      const char* missing = nullptr;
      expect_copy_error( "COPY startup incomplete, call poll()", [ & ] { return start.columns(); } );
      expect_copy_error( "await co_ready()", [ & ] { start.insert( 1, "bad" ); } );
      expect_copy_error( "COPY startup incomplete", [ & ] { start.insert_raw( missing ); } );
      expect( [ & ] { return c.try_flush(); } );
      expect( [ & ] { return c.describe_start( in ); } );
      expect( [ & ] { return child->rollback_start(); } );
      expect( [ & ] { return c.make_cancel_handle(); } );
      std::ignore = start.make_cancel_handle();
      expect_copy_error( "COPY startup incomplete, call poll()", [ & ] { return start.try_finish(); } );
      auto writer = std::move( start );
      inactive( start );
      ready( writer );
      TEST_ASSERT( writer.columns() == 2 );
      expect< std::invalid_argument >( [ & ] { writer.insert_raw( missing ); } );
      expect< std::invalid_argument >( [ & ] { writer.insert_raw( "truncated\0suffix" ); } );
      expect< std::invalid_argument >( [ & ] { writer.insert( copy_value{} ); } );
      expect< std::runtime_error >( [ & ] { writer.insert( 0, copy_value{} ); } );
      writer.insert( 1, "a\tb\nc\\" );
      ready( writer );
      writer.insert( std::tuple( 2, null ) );
      ready( writer );
      writer.insert_raw( std::string( "3\tlast\n" ) );
      TEST_ASSERT( ( finish( writer ) == 3 ) && ( writer.columns() == 2 ) );
      inactive( writer );
      expect_copy_error( "COPY transfer already finished", [ & ] { writer.insert_raw( "" ); } );
      expect_copy_error( "COPY transfer already finished", [ & ] { writer.insert_raw( missing ); } );
      TEST_ASSERT( complete_attempt( child->commit_start() ) );

      auto reader = table_reader::start( tr, out );
      expect_copy_error( "COPY startup incomplete, call poll()", [ & ] { return reader.try_get_row(); } );
      ready( reader );
      TEST_ASSERT( ( reader.columns() == 2 ) && !reader.has_row() );
      TEST_ASSERT( next( reader ) );
      const auto row = reader.row();
      const auto field = row[ 1 ];
      const auto fields = row.fields();
      std::ignore = reader.make_cancel_handle();
      auto moved = std::move( reader );
      inactive( reader );
      expect_copy_error( "empty COPY handle", [ & ] { return reader.parse_row(); } );
      TEST_ASSERT( ( row.get< int >( 0 ) == 1 ) && ( field.view() == "a\tb\nc\\" ) );
      TEST_ASSERT( ( fields.data() == moved.row().fields().data() ) && ( fields[ 1 ] == field.view().data() ) );
      const auto bytes = raw( moved );
      reader = std::move( moved );
      inactive( moved );
      TEST_ASSERT( ( bytes == "2\t\\N\n" ) && !reader.has_row() );
      TEST_ASSERT( reader.parse_row() && reader.parse_row() );
      TEST_ASSERT( ( reader.row().fields().size() == 2 ) && reader.row().is_null( 1 ) );
      TEST_ASSERT( next( reader ) && ( reader.row().slice( 1, 1 ).as< std::string >() == "last" ) );
      TEST_ASSERT( !next( reader ) && !reader.has_row() );
      inactive( reader );
      TEST_ASSERT( complete_attempt( tr->commit_start() ) );
      auto empty = table_reader::start( c.direct(), "COPY (SELECT 1 WHERE FALSE) TO STDOUT" );
      ready( empty );
      TEST_ASSERT( !next( empty ) );
      auto zero = table_writer::start( c.direct(), in );
      ready( zero );
      zero.insert_raw( "" );
      TEST_ASSERT( ( finish( zero ) == 0 ) && c.is_idle() );
   }

   void check_bounded_writes( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_batches (id integer PRIMARY KEY, payload text)" );
      forbid_wait( c );
      const auto tr = c.direct();
      auto writer = table_writer::start( tr, "COPY nb_batches FROM STDIN" );
      ready( writer );

      // Each payload spans a buffer boundary. Later buffers also cross row boundaries.
      constexpr std::size_t limit = 64 * 1024;
      std::string input;
      for( int i = 0; i < 32; ++i ) {
         input += std::to_string( i ) + '\t' + std::string( limit, static_cast< char >( 'A' + i % 26 ) ) + '\n';
      }
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      std::string_view remaining = input;
      while( !remaining.empty() ) {
         const auto part = remaining.substr( 0, limit );
         writer.insert_raw( part );
         remaining.remove_prefix( part.size() );
         while( !writer.poll() ) {
            wait_ready( writer, deadline );
         }
      }
      TEST_ASSERT( finish( writer ) == 32 );

      auto reader = table_reader::start( tr, "COPY (SELECT * FROM nb_batches ORDER BY id) TO STDOUT" );
      ready( reader );
      remaining = input;
      for( auto bytes = raw( reader ); !bytes.empty(); bytes = raw( reader ) ) {
         TEST_ASSERT( remaining.starts_with( bytes ) );
         remaining.remove_prefix( bytes.size() );
      }
      TEST_ASSERT( remaining.empty() && c.is_idle() );
   }

   void check_incremental_discard( connection& c, const bool fail )
   {
      forbid_wait( c );
      const auto tr = c.direct();
      constexpr auto success = "COPY (SELECT repeat('x', 1024), i FROM generate_series(1, 4096) i) TO STDOUT";
      constexpr auto late_error = "COPY (SELECT repeat('x', 1024), 1 / (4096 - i) FROM generate_series(1, 4096) i) TO STDOUT";
      auto reader = table_reader::start( tr, fail ? late_error : success );
      ready( reader );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      int chunks = 0;
      const auto discard_batch = [ & ] {
         for( int i = 0; i < 8; ++i ) {
            const auto data = reader.try_get_raw_data();
            if( !data ) {
               wait_ready( reader, deadline );
               return false;
            }
            if( data->empty() ) {
               return true;
            }
            ++chunks;
         }
         // Yield with no socket wait. The next batch may already be buffered.
         return false;
      };
      try {
         while( !discard_batch() ) {
            if( PQgetCurrentTimeUSec() >= deadline ) {
               TEST_FAILED;
            }
         }
         TEST_ASSERT( !fail && ( chunks == 4096 ) );
      }
      catch( const division_by_zero& ) {
         TEST_ASSERT( fail && ( chunks > 8 ) );
      }
      inactive( reader );
      TEST_ASSERT( c.is_idle() );
      auto check = table_reader::start( tr, "COPY (SELECT 42) TO STDOUT" );
      ready( check );
      TEST_ASSERT( next( check ) && ( check.row().as< int >() == 42 ) );
      TEST_ASSERT( !next( check ) );
   }

   void check_binary( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_bin (n integer)" );
      forbid_wait( c );
      auto reader = table_reader::start( c.direct(), "COPY (VALUES (7), (42)) TO STDOUT (FORMAT binary)" );
      ready( reader );
      TEST_ASSERT( !reader.parse_row() );
      expect_copy_error( "binary COPY, use raw reads", [ & ] { return reader.try_get_row(); } );
      std::string bytes;
      for( auto data = raw( reader ); !data.empty(); data = raw( reader ) ) {
         expect_copy_error( "binary COPY, use raw reads", [ & ] { return reader.parse_row(); } );
         bytes += data;
      }
      TEST_ASSERT( !reader.parse_row() );
      auto writer = table_writer::start( c.direct(), "COPY nb_bin FROM STDIN (FORMAT binary)" );
      ready( writer );
      expect_copy_error( "binary COPY, use insert_raw()", [ & ] { writer.insert( 1 ); } );
      writer.insert_raw( binary_view{} );
      ready( writer );
      writer.insert_raw( std::string_view( bytes ).substr( 0, 12 ) );
      ready( writer );
      writer.insert_raw( to_binary_view( bytes ).subspan( 12 ) );
      TEST_ASSERT( finish( writer ) == 2 );
      auto check = table_reader::start( c.direct(), "COPY (SELECT sum(n) FROM nb_bin) TO STDOUT" );
      ready( check );
      TEST_ASSERT( next( check ) && ( check.row().as< int >() == 49 ) );
      drain( check );
   }

   void check_no_current_row( nonblocking_table_reader& reader )
   {
      TEST_ASSERT( !reader.has_row() );
      expect( [ & ] { return reader.row(); } );
      TEST_ASSERT( !reader.parse_row() );
   }

   void check_errors( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_errors (n integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      const auto direct = c.direct();
      direct->send( "SELECT 42" );
      expect( [ & ] { return table_reader::start( direct, "COPY nb_errors TO STDOUT" ); } );
      TEST_ASSERT( direct->get_result().as< int >() == 42 );
      const auto pl = direct->pipeline();
      expect( [ & ] { return table_writer::start( direct, "COPY nb_errors FROM STDIN" ); } );
      pl->finish();
      forbid_wait( c );
      auto bad = table_reader::start( direct, "COPY no_such_nb_table TO STDOUT" );
      expect< undefined_table >( [ & ] { ready( bad ); } );
      auto empty_reader = table_reader::start( direct, "" );
      expect_copy_error< error >( "unexpected empty query", [ & ] { ready( empty_reader ); } );
      inactive( empty_reader );
      auto empty_writer = table_writer::start( direct, "" );
      expect_copy_error< error >( "unexpected empty query", [ & ] { ready( empty_writer ); } );
      inactive( empty_writer );
      TEST_ASSERT( complete_attempt( direct->execute_start( "SELECT 42" ) ).as< int >() == 42 );
      auto command = table_reader::start( direct, "DELETE FROM nb_errors" );
      expect_copy_error< error >( "COPY reader requires COPY TO STDOUT", [ & ] { ready( command ); } );
      auto query = table_writer::start( direct, "SELECT 42" );
      expect_copy_error< error >( "COPY writer requires COPY FROM STDIN", [ & ] { ready( query ); } );
      TEST_ASSERT( c.is_idle() );

      auto reader = table_reader::start( direct, "COPY (VALUES ('bad'), (E'bad\\trow'), ('42')) TO STDOUT WITH (FORMAT csv)" );
      ready( reader );
      TEST_ASSERT( next( reader ) );
      expect< conversion_error >( [ & ] { return reader.row().as< int >(); } );
      TEST_ASSERT( reader.row().as< std::string >() == "bad" );
      expect< result_error >( [ & ] { return next( reader ); } );
      check_no_current_row( reader );
      TEST_ASSERT( next( reader ) && ( reader.row().as< int >() == 42 ) );
      drain( reader );
      auto invalid = table_writer::start( direct, "COPY nb_errors FROM STDIN" );
      ready( invalid );
      invalid.insert_raw( "invalid\n" );
      expect< invalid_text_representation >( [ & ] { finish( invalid ); } );
      auto rejected = table_writer::start( direct, "COPY nb_errors FROM STDIN" );
      ready( rejected );
      rejected.insert_raw( "invalid\n" );
      expect< invalid_text_representation >( [ & ] { abort_copy( rejected ); } );
      inactive( rejected );
      TEST_ASSERT( c.is_idle() );
      auto late = table_writer::start( direct, "COPY nb_errors FROM STDIN" );
      ready( late );
      late.insert_raw( "1\n1\n" );
      expect< unique_violation >( [ & ] { finish( late ); } );
      auto aborted = table_writer::start( direct, "COPY nb_errors FROM STDIN" );
      ready( aborted );
      aborted.insert( 1 );
      abort_copy( aborted );
      TEST_ASSERT( c.is_idle() );
   }

   void check_savepoint_recovery( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_recovery (id integer)" );
      forbid_wait( c );
      const auto tr = complete_attempt( c.transaction_start() );
      complete_attempt( tr->execute_start( "INSERT INTO nb_recovery VALUES (42)" ) );

      const auto input = complete_attempt( tr->subtransaction_start() );
      auto failed = table_writer::start( input, "COPY nb_recovery FROM STDIN" );
      ready( failed );
      failed.insert_raw( "1\ninvalid\n" );
      expect< invalid_text_representation >( [ & ] { finish( failed ); } );
      inactive( failed );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      TEST_ASSERT( complete_attempt( input->rollback_start() ) );
      TEST_ASSERT( complete_attempt( tr->execute_start( "SELECT id FROM nb_recovery" ) ).as< int >() == 42 );

      const auto output = complete_attempt( tr->subtransaction_start() );
      auto reader = table_reader::start( output, "COPY (SELECT 10 / i FROM generate_series(2, 0, -1) i) TO STDOUT" );
      ready( reader );
      TEST_ASSERT( next( reader ) );
      expect< division_by_zero >( [ & ] { drain( reader ); } );
      inactive( reader );
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      TEST_ASSERT( complete_attempt( output->rollback_start() ) );

      // Reuse the parent and check the server's count even when every input row is filtered out.
      constexpr auto sql = "COPY nb_recovery FROM STDIN WHERE id > 0";
      auto writer = table_writer::start( tr, sql );
      ready( writer );
      writer.insert_raw( "-1\n0\n1\n" );
      TEST_ASSERT( finish( writer ) == 1 );
      auto filtered = table_writer::start( tr, sql );
      ready( filtered );
      filtered.insert( 0 );
      TEST_ASSERT( finish( filtered ) == 0 );
      TEST_ASSERT( complete_attempt( tr->commit_start() ) );
      TEST_ASSERT( complete_attempt( c.execute_start( "SELECT id FROM nb_recovery ORDER BY id" ) ).as_container< std::vector< int > >() == std::vector< int >{ 1, 42 } );
   }

   void check_deferred_constraint( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_unique (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
      forbid_wait( c );
      const auto tr = complete_attempt( c.transaction_start() );
      auto writer = table_writer::start( tr, "COPY nb_unique FROM STDIN" );
      ready( writer );
      writer.insert_raw( "1\n1\n" );
      TEST_ASSERT( finish( writer ) == 2 );
      inactive( writer );
      expect< unique_violation >( [ & ] { complete_attempt( tr->commit_start() ); } );
      TEST_ASSERT( complete_attempt( c.execute_start( "SELECT * FROM nb_unique" ) ).empty() );
   }

   void check_drain_writes( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_drained (id integer)" );
      forbid_wait( c );
      constexpr auto count_rows = "SELECT count(*) FROM nb_drained";
      auto direct = table_reader::start( c.direct(), "COPY (INSERT INTO nb_drained VALUES (1), (2) RETURNING id) TO STDOUT" );
      ready( direct );
      TEST_ASSERT( next( direct ) );
      drain( direct );
      inactive( direct );
      TEST_ASSERT( complete_attempt( c.execute_start( count_rows ) ).as< int >() == 2 );

      const auto tr = complete_attempt( c.transaction_start() );
      auto reader = table_reader::start( tr, "COPY (INSERT INTO nb_drained VALUES (3), (4) RETURNING id) TO STDOUT" );
      ready( reader );
      drain( reader );
      inactive( reader );
      TEST_ASSERT( complete_attempt( tr->execute_start( count_rows ) ).as< int >() == 4 );
      TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
      TEST_ASSERT( complete_attempt( c.execute_start( count_rows ) ).as< int >() == 2 );
   }

   void check_parent_release( connection& c )
   {
      auto tr = c.transaction();
      const std::weak_ptr owner = tr;
      forbid_wait( c );
      int abandoned = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->transaction.abandoned = [ & ]( const auto& ) { ++abandoned; };
      c.set_log_handler( logger );
      auto reader = table_reader::start( tr, "COPY (SELECT 1) TO STDOUT" );
      tr.reset();
      ready( reader );
      TEST_ASSERT( !owner.expired() && c.is_open() );
      drain( reader );
      inactive( reader );
      TEST_ASSERT( owner.expired() && !c.is_open() && ( abandoned == 1 ) );
      c.reset_log_handler();
   }

   void check_abandon( connection_pool& pool )
   {
      {
         auto reader = table_reader::start( pool.connection()->direct(), "COPY (SELECT 1) TO STDOUT" );
         TEST_ASSERT( pool.statistics().borrowed == 1 );
         ready( reader );
         TEST_ASSERT( next( reader ) );
         reader = table_reader::start( pool.connection()->direct(), "COPY (SELECT 2) TO STDOUT" );
         TEST_ASSERT( pool.statistics().borrowed == 1 );
      }
      TEST_ASSERT( pool.statistics().total() == 0 );
      {
         auto reader = table_reader::start( pool.connection()->direct(), "COPY (SELECT 1) TO STDOUT" );
         ready( reader );
         drain( reader );
         TEST_ASSERT( pool.statistics().idle == 1 );
      }
      pool.connection()->execute( "CREATE TEMP TABLE nb_abandon (id integer)" );
      auto completed = table_writer::start( pool.connection()->direct(), "COPY nb_abandon FROM STDIN" );
      ready( completed );
      completed.insert( 1 );
      TEST_ASSERT( finish( completed ) == 1 );
      inactive( completed );
      const auto stats = pool.statistics();
      TEST_ASSERT( ( stats.idle == 1 ) && ( stats.borrowed == 0 ) );

      const auto c = pool.connection();
      int invalidations = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.invalidated = [ & ]( const auto& ) { ++invalidations; };
      c->set_log_handler( logger );
      forbid_wait( *c );
      {
         auto writer = table_writer::start( c->direct(), "COPY nb_abandon FROM STDIN" );
         ready( writer );
         writer.insert( 17 );
         writer = std::move( completed );
         TEST_ASSERT( !c->is_open() && ( invalidations == 1 ) );
         inactive( writer );
      }
      TEST_ASSERT( !c->is_open() && ( invalidations == 1 ) );
      c->reset_log_handler();
   }

   void check_direction( connection& c, const bool reader )
   {
      c.execute( "CREATE TEMP TABLE nb_direction (id integer)" );
      forbid_wait( c );
      if( reader ) {
         auto transfer = table_reader::start( c.direct(), "COPY nb_direction FROM STDIN" );
         expect_copy_error< error >( "COPY reader requires COPY TO STDOUT, got COPY FROM STDIN, connection closed", [ & ] { ready( transfer ); } );
      }
      else {
         auto transfer = table_writer::start( c.direct(), "COPY nb_direction TO STDOUT" );
         expect_copy_error< error >( "COPY writer requires COPY FROM STDIN, got COPY TO STDOUT, connection closed", [ & ] { ready( transfer ); } );
      }
      TEST_ASSERT( !c.is_open() );
   }

   struct counted_value
   {
      int& calls;

      auto to_taopq() const -> std::string
      {
         ++calls;
         return std::string( 8 * 1024 * 1024, 'x' );
      }
   };

   void check_raw_ownership( connection& c, transaction& blocker, nonblocking_table_writer& writer )
   {
      std::string expected;
      for( char ch = 'a'; ch <= 'h'; ++ch ) {
         expected.append( 1024 * 1024, ch );
      }
      auto bytes = expected + '\n';
      writer.insert_raw( bytes );
      TEST_ASSERT( !writer.poll() && writer.interest().write );
      expect_copy_error( "COPY insertion pending", [ & ] { writer.insert_raw( "truncated\0suffix" ); } );

      // Keep the storage alive but overwrite it before the remaining chunks reach libpq.
      std::ranges::fill( bytes, 'x' );
      bool resumed = false;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.put_copy_data.before = [ & ]( const auto&, std::size_t ) { resumed = true; };
      c.set_log_handler( logger );
      blocker.rollback();
      TEST_ASSERT( finish( writer ) == 2 );
      c.reset_log_handler();
      TEST_ASSERT( resumed );
      const auto check = complete_attempt( c.execute_start( "SELECT value FROM nb_slow WHERE value <> 'first'" ) );
      TEST_ASSERT( check.as< std::string_view >() == expected );
   }

   enum class pending_write
   {
      typed_finish,
      await_ready,
      raw_finish,
      raw_abort
   };

   auto finish_insert( nonblocking_table_writer& writer ) -> task< void >
   {
      co_await writer.co_ready();
   }

   void check_backpressure( connection& c, connection& other, const pending_write action )
   {
      c.execute( "CREATE TEMP TABLE nb_slow (value text)" );
      c.execute( "CREATE FUNCTION pg_temp.slow_write() RETURNS trigger LANGUAGE plpgsql AS $$ "
                 "BEGIN PERFORM pg_advisory_xact_lock(17423,pg_backend_pid()); RETURN NEW; END $$" );
      c.execute( "CREATE TRIGGER slow_write BEFORE INSERT ON nb_slow FOR EACH ROW EXECUTE FUNCTION pg_temp.slow_write()" );
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17423,$1::integer)", c.backend_pid() );
      forbid_wait( c );
      auto writer = table_writer::start( c.direct(), "COPY nb_slow FROM STDIN" );
      ready( writer );
      writer.insert( "first" );
      ready( writer );
      if( action == pending_write::raw_finish ) {
         check_raw_ownership( c, *blocker, writer );
         return;
      }

      int calls = 0;
      const bool abort = ( action == pending_write::raw_abort );
      if( abort ) {
         std::string bytes( 8 * 1024 * 1024, 'a' );
         bytes += '\n';
         writer.insert_raw( bytes );
      }
      else {
         writer.insert( counted_value{ calls } );
      }
      if( action != pending_write::await_ready ) {
         TEST_ASSERT( !writer.poll() && writer.interest().read && writer.interest().write );
      }
      expect_copy_error( "poll() or await co_ready()", [ & ] { writer.insert( counted_value{ calls } ); } );
      TEST_ASSERT( calls == ( abort ? 0 : 1 ) );
      auto moved = std::move( writer );
      inactive( writer );
      if( action == pending_write::await_ready ) {
         auto op = finish_insert( moved );
         TEST_ASSERT( !op.poll() );
         const auto interest = op.interest();
         TEST_ASSERT( ( interest.socket == c.socket() ) && interest.read && interest.write );
         blocker->rollback();
         internal::wait_for_interest( interest, PQgetCurrentTimeUSec() + 10'000'000 );
         TEST_ASSERT( complete_attempt( op ) );
         TEST_ASSERT( ( finish( moved ) == 2 ) && ( calls == 1 ) );
      }
      else if( abort ) {
         TEST_ASSERT( !moved.try_abort() );
         expect_copy_error( "try_abort() or await co_abort()", [ & ] { return moved.poll(); } );
         expect_copy_error( "COPY abort in progress, continue with try_abort()", [ & ] { return moved.try_finish(); } );
         blocker->rollback();
         abort_copy( moved );
      }
      else {
         TEST_ASSERT( !moved.try_finish() );
         expect_copy_error( "try_finish() or await co_finish()", [ & ] { moved.insert( counted_value{ calls } ); } );
         expect_copy_error( "continue with try_finish()", [ & ] { return moved.try_abort(); } );
         writer = std::move( moved );
         inactive( moved );
         blocker->rollback();
         TEST_ASSERT( ( finish( writer ) == 2 ) && ( calls == 1 ) );
      }
      auto check = table_reader::start( c.direct(), "COPY (SELECT length(value) FROM nb_slow ORDER BY length(value)) TO STDOUT" );
      ready( check );
      if( !abort ) {
         TEST_ASSERT( next( check ) && ( check.row().as< int >() == 5 ) );
         TEST_ASSERT( next( check ) && ( check.row().as< int >() == ( 8 * 1024 * 1024 ) ) );
      }
      TEST_ASSERT( !next( check ) );
   }

   void cancel_blocked_writer( connection& c, transaction& blocker, cancel_handle& handle, const bool nonblocking )
   {
      // Flush the single buffered row without sending CopyFail yet.
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      auto* conn = c.underlying_raw_ptr();
      while( const int status = PQflush( conn ) ) {
         TEST_ASSERT( status == 1 );
         internal::wait_for_interest( { PQsocket( conn ), false, true }, deadline );
      }
      const auto wait_for_lock = [ & ]( const bool waiting ) {
         while( blocker.execute( "SELECT EXISTS (SELECT FROM pg_locks WHERE pid=$1 AND locktype='advisory' AND NOT granted)", c.backend_pid() ).as< bool >() != waiting ) {
            if( PQgetCurrentTimeUSec() >= deadline ) {
               TEST_FAILED;
            }
         }
      };
      wait_for_lock( true );
      if( nonblocking ) {
         TEST_ASSERT( complete_attempt( handle.cancel_start() ) );
      }
      else {
         handle.cancel();
      }
      // The blocker still owns the lock, so the cancellation interrupted COPY.
      wait_for_lock( false );
   }

   void check_writer_cancellation( connection& c, connection& other, const bool nonblocking )
   {
      c.execute( "CREATE TEMP TABLE canceled_write (n integer)" );
      c.execute( "CREATE FUNCTION pg_temp.cancel_write() RETURNS trigger LANGUAGE plpgsql AS $$ "
                 "BEGIN IF NEW.n = 1 THEN RAISE EXCEPTION USING ERRCODE = '57014', MESSAGE = 'independent cancellation'; END IF; "
                 "PERFORM pg_advisory_xact_lock(17426,pg_backend_pid()); RETURN NEW; END $$" );
      c.execute( "CREATE TRIGGER cancel_write BEFORE INSERT ON canceled_write FOR EACH ROW EXECUTE FUNCTION pg_temp.cancel_write()" );
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17426,$1::integer)", c.backend_pid() );
      const auto sql = "COPY canceled_write FROM STDIN";
      enum class scenario
      {
         trigger_abort,
         trigger_finish,
         cancellation_abort,
         automatic_abort
      };
      for( const auto test : { scenario::trigger_abort, scenario::trigger_finish, scenario::cancellation_abort, scenario::automatic_abort } ) {
         if( nonblocking && ( test == scenario::automatic_abort ) ) {
            continue;
         }
         const bool dispatch = ( test == scenario::cancellation_abort );
         bool observed = false;
         const auto tr = c.transaction();
         const auto logger = std::make_shared< tao::pq::log >();
         logger->connection.get_result.result = [ &observed, dispatch ]( const auto&, const PGresult* r ) {
            if( r && ( PQresultStatus( r ) == PGRES_FATAL_ERROR ) ) {
               const auto* state = PQresultErrorField( r, PG_DIAG_SQLSTATE );
               TEST_ASSERT( state && ( std::string_view( state ) == "57014" ) );
               if( !dispatch ) {
                  const auto* message = PQresultErrorField( r, PG_DIAG_MESSAGE_PRIMARY );
                  TEST_ASSERT( message && ( std::string_view( message ) == "independent cancellation" ) );
               }
               observed = true;
            }
         };
         logger->table_writer.destructor_cleanup_failed = []( const auto& ) { TEST_FAILED; };
         c.set_log_handler( logger );
         if( nonblocking ) {
            forbid_wait( c );
            auto writer = table_writer::start( tr, sql );
            ready( writer );
            writer.insert( dispatch ? 2 : 1 );
            ready( writer );
            if( dispatch ) {
               auto handle = writer.make_cancel_handle();
               cancel_blocked_writer( c, *blocker, handle, true );
            }
            if( test == scenario::trigger_finish ) {
               expect< query_canceled >( [ & ] { finish( writer ); } );
            }
            else {
               abort_copy( writer );
            }
            inactive( writer );
         }
         else {
            auto handle = c.make_cancel_handle();
            table_writer writer( tr, sql );
            writer.insert( dispatch ? 2 : 1 );
            if( dispatch ) {
               cancel_blocked_writer( c, *blocker, handle, false );
            }
            if( test == scenario::trigger_finish ) {
               expect< query_canceled >( [ & ] { std::ignore = writer.finish(); } );
            }
            else if( test != scenario::automatic_abort ) {
               writer.abort();
            }
         }
         c.reset_log_handler();
         TEST_ASSERT( observed && ( c.transaction_status() == transaction_status::error ) );
         if( nonblocking ) {
            TEST_ASSERT( complete_attempt( tr->rollback_start() ) );
            c.reset_poll_callback();
            c.reset_timeout();
         }
         else {
            tr->rollback();
         }
         TEST_ASSERT( c.is_idle() && c.execute( "SELECT * FROM canceled_write" ).empty() );
      }
      blocker->rollback();
   }

   enum class pending_read
   {
      typed,
      raw,
      drain,
      cancel
   };

   void check_pending_read( connection& c, connection& other, const pending_read action )
   {
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17424,$1::integer)", c.backend_pid() );
      const auto tr = c.transaction();
      forbid_wait( c );
      // Send enough rows to fill the server's output buffer, then hold back the final row.
      auto reader = table_reader::start( tr, "COPY (SELECT i, CASE WHEN i = 33 THEN pg_advisory_xact_lock(17424,pg_backend_pid())::text "
                                             "ELSE repeat('x', 1024) END FROM generate_series(1,33) i ORDER BY i) TO STDOUT" );
      ready( reader );
      TEST_ASSERT( next( reader ) && ( reader.row().get< int >( 0 ) == 1 ) );
      int rows = 1;
      if( action == pending_read::typed ) {
         while( true ) {
            const auto status = reader.try_get_row();
            if( status == copy_read_status::pending ) {
               break;
            }
            TEST_ASSERT( ( status == copy_read_status::row ) && ( reader.row().get< int >( 0 ) == ++rows ) );
         }
      }
      else if( action == pending_read::raw ) {
         while( const auto data = reader.try_get_raw_data() ) {
            TEST_ASSERT( !data->empty() && reader.parse_row() );
            TEST_ASSERT( reader.row().get< int >( 0 ) == ++rows );
         }
      }
      else {
         TEST_ASSERT( !reader.try_drain() );
      }

      // Even a pending operation invalidates the previous row. Inspect only the reader.
      check_no_current_row( reader );
      const auto interest = reader.interest();
      TEST_ASSERT( interest.read && !interest.write );

      if( action == pending_read::cancel ) {
         auto handle = reader.make_cancel_handle();
         auto moved = std::move( reader );
         inactive( reader );
         TEST_ASSERT( ( moved.interest().socket == interest.socket ) && moved.interest().read && !moved.interest().write );
         expect_copy_error( "try_drain() or await co_drain()", [ & ] { return moved.poll(); } );
         expect_copy_error( "COPY reader is draining, continue with try_drain()", [ & ] { return moved.try_get_row(); } );
         TEST_ASSERT( complete_attempt( handle.cancel_start() ) );
         expect< query_canceled >( [ & ] { drain( moved ); } );
         inactive( moved );
         check_no_current_row( moved );
         TEST_ASSERT( c.transaction_status() == transaction_status::error );
         TEST_ASSERT( complete_attempt( tr->rollback_start() ) && c.is_idle() );
         blocker->rollback();
         return;
      }

      blocker->rollback();
      if( action == pending_read::drain ) {
         drain( reader );
      }
      else if( action == pending_read::raw ) {
         while( !raw( reader ).empty() ) {
            TEST_ASSERT( reader.parse_row() && ( reader.row().get< int >( 0 ) == ++rows ) );
         }
         TEST_ASSERT( rows == 33 );
      }
      else {
         while( next( reader ) ) {
            TEST_ASSERT( reader.row().get< int >( 0 ) == ++rows );
         }
         TEST_ASSERT( rows == 33 );
      }
      inactive( reader );
      check_no_current_row( reader );
      expect_copy_error( "COPY transfer already finished", [ & ] { return reader.try_get_row(); } );
      TEST_ASSERT( complete_attempt( tr->execute_start( "SELECT 42" ) ).as< int >() == 42 );
      TEST_ASSERT( complete_attempt( tr->commit_start() ) && c.is_idle() );
   }

   void check_delayed_finish( connection& c, connection& other, const bool disconnect )
   {
      c.execute( "SET client_min_messages = notice" );
      c.execute( "CREATE TEMP TABLE nb_deferred (n integer)" );
      c.execute( "CREATE FUNCTION pg_temp.slow_finish() RETURNS trigger LANGUAGE plpgsql AS $$ "
                 "BEGIN RAISE NOTICE 'waiting'; PERFORM pg_advisory_xact_lock(17425,pg_backend_pid()); "
                 "RAISE EXCEPTION 'late failure' USING ERRCODE = '40001'; END $$" );
      c.execute( "CREATE CONSTRAINT TRIGGER slow_finish AFTER INSERT ON nb_deferred DEFERRABLE INITIALLY DEFERRED "
                 "FOR EACH ROW EXECUTE FUNCTION pg_temp.slow_finish()" );
      const auto blocker = other.transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17425,$1::integer)", c.backend_pid() );
      forbid_wait( c );
      auto writer = table_writer::start( c.direct(), "COPY nb_deferred FROM STDIN" );
      ready( writer );
      bool seen = false;
      c.set_notice_handler( [ & ]( const notice& ) { seen = true; } );
      writer.insert( 1 );
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      while( !seen ) {
         TEST_ASSERT( !writer.try_finish() );
         if( !seen ) {
            wait_ready( writer, deadline );
         }
      }
      TEST_ASSERT( !writer.try_finish() );
      if( disconnect ) {
         TEST_ASSERT( blocker->execute( "SELECT pg_terminate_backend($1)", c.backend_pid() ).as< bool >() );
         expect< error >( [ & ] { finish( writer ); } );
         TEST_ASSERT( !c.is_open() );
      }
      else {
         blocker->rollback();
         expect< serialization_failure >( [ & ] { finish( writer ); } );
         TEST_ASSERT( c.is_idle() );
      }
      inactive( writer );
   }

   void check_callbacks( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_callbacks (v text)" );
      forbid_wait( c );
      auto writer = table_writer::start( c.direct(), "COPY nb_callbacks FROM STDIN" );
      ready( writer );
      const auto logger = std::make_shared< tao::pq::log >();
      std::string data = "original\n";
      logger->connection.put_copy_data.before = [ & ]( const auto&, std::size_t ) {
         data.assign( 1000, 'x' );
         expect_copy_error( "recursive COPY operation", [ & ] { writer.insert( "nested" ); } );
         const char* missing = nullptr;
         expect_copy_error( "recursive COPY operation", [ & ] { writer.insert_raw( missing ); } );
         expect( [ & ] { return writer.try_abort(); } );
         expect( [ & ] { return writer.make_cancel_handle(); } );
         expect( [ & ] { c.close(); } );
      };
      c.set_log_handler( logger );
      writer.insert_raw( data );
      TEST_ASSERT( finish( writer ) == 1 );
      auto reader = table_reader::start( c.direct(), "COPY nb_callbacks TO STDOUT" );
      ready( reader );
      bool checked = false;
      logger->connection.get_copy_data.before = [ & ]( const auto& ) {
         expect_copy_error( "recursive COPY operation", [ & ] { return reader.try_drain(); } );
         checked = true;
      };
      TEST_ASSERT( next( reader ) && checked && ( reader.row().as< std::string >() == "original" ) );
      TEST_ASSERT( !next( reader ) && c.is_idle() );
      c.reset_log_handler();
   }

   void check_conversion_callbacks( connection& c )
   {
      forbid_wait( c );
      auto reader = table_reader::start( c.direct(), "COPY (SELECT 'original', NULL::text) TO STDOUT" );
      ready( reader );
      TEST_ASSERT( next( reader ) );
      const auto row = reader.row();
      unsigned calls = 0;
      on_conversion = [ & ] {
         ++calls;
         TEST_ASSERT( reader.interest().socket == c.socket() );
         TEST_ASSERT( row.get< std::string >( 0 ) == "original" );
         expect< conversion_error >( [ & ] { return row.get< int >( 0 ); } );
      };
      TEST_ASSERT( row[ 0 ].as< converted_text >().text == "original" );
      TEST_ASSERT( row.slice( 1, 1 )[ 0 ].as< converted_text >().text == "missing" );
      TEST_ASSERT( !row[ 1 ].optional< converted_text >() );
      TEST_ASSERT( calls == 2 );
      on_conversion = [] { throw std::runtime_error( "conversion failed" ); };
      expect< std::runtime_error >( [ & ] { return row.get< converted_text >( 0 ); } );
      on_conversion = {};
      TEST_ASSERT( reader.row().get< converted_text >( 0 ).text == "original" );
      TEST_ASSERT( !next( reader ) && c.is_idle() );
   }

   void check_command_tag( connection& c )
   {
      c.execute( "CREATE TEMP TABLE nb_tag (n integer)" );
      forbid_wait( c );
      const auto logger = std::make_shared< tao::pq::log >();
      bool injected = false;
      logger->connection.get_result.before = [ & ]( const auto&, auto ) {
         if( !injected ) {
            // Replace COPY count with a successful command that also has a row count.
            auto* raw = c.underlying_raw_ptr();
            PQclear( PQgetResult( raw ) );
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "DELETE FROM nb_tag WHERE false" ) == 1 );
            injected = true;
         }
      };
      auto writer = table_writer::start( c.direct(), "COPY nb_tag FROM STDIN" );
      ready( writer );
      writer.insert( 42 );
      c.set_log_handler( logger );
      expect< result_error >( [ & ] { finish( writer ); } );
      c.reset_log_handler();
      TEST_ASSERT( injected && c.is_idle() );
      auto reader = table_reader::start( c.direct(), "COPY nb_tag TO STDOUT" );
      ready( reader );
      TEST_ASSERT( next( reader ) && ( reader.row().as< int >() == 42 ) );
      injected = false;
      c.set_log_handler( logger );
      expect< result_error >( [ & ] { drain( reader ); } );
      c.reset_log_handler();
      TEST_ASSERT( injected && c.is_idle() );
   }

   void check_closed( connection& c, const bool starting )
   {
      forbid_wait( c );
      auto reader = table_reader::start( c.direct(), "COPY (SELECT 42) TO STDOUT" );
      if( !starting ) {
         ready( reader );
      }
      c.close();
      expect< connection_error >( [ & ] { return reader.make_cancel_handle(); } );
      expect< connection_error >( [ & ] { return starting ? reader.poll() : reader.try_drain(); } );
      inactive( reader );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_manual_transaction( *connection::create( info ) );
      check_null_access( *connection::create( info ) );
      check_expansion( *connection::create( info ) );
      check_statement_views( *connection::create( info ) );
      check_roundtrip( *connection::create( info ) );
      check_bounded_writes( *connection::create( info ) );
      check_binary( *connection::create( info ) );
      check_errors( *connection::create( info ) );
      check_savepoint_recovery( *connection::create( info ) );
      check_deferred_constraint( *connection::create( info ) );
      check_drain_writes( *connection::create( info ) );
      check_parent_release( *connection::create( info ) );
      check_abandon( *connection_pool::create( info ) );
      check_callbacks( *connection::create( info ) );
      check_conversion_callbacks( *connection::create( info ) );
      check_command_tag( *connection::create( info ) );
      const auto other = connection::create( info );
      for( const auto action : { pending_write::typed_finish, pending_write::await_ready, pending_write::raw_finish, pending_write::raw_abort } ) {
         check_backpressure( *connection::create( info ), *other, action );
      }
      for( const auto action : { pending_read::typed, pending_read::raw, pending_read::drain, pending_read::cancel } ) {
         check_pending_read( *connection::create( info ), *other, action );
      }
      for( const bool flag : { false, true } ) {
         check_incremental_discard( *connection::create( info ), flag );
         check_closed( *connection::create( info ), flag );
         check_direction( *connection::create( info ), flag );
         check_writer_cancellation( *connection::create( info ), *other, flag );
         check_delayed_finish( *connection::create( info ), *other, flag );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
