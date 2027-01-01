// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

namespace
{
   using namespace tao::pq;
   using internal::complete_attempt;
   using internal::expect;

   auto write_ids( connection& c ) -> task< std::size_t >
   {
      auto writer = table_writer::start(
         c.direct(), "COPY samples (id) FROM STDIN" );
      co_await writer.co_ready();

      for( int id = 1; id <= 3; ++id ) {
         writer.insert( id );
         // Resume the insertion without submitting the row again.
         co_await writer.co_ready();
      }
      co_return co_await writer.co_finish();
   }

#if defined( __clang__ ) && defined( _MSC_VER ) && defined( _M_X64 ) && ( __clang_major__ == 22 )
   // clang-cl 22.1.3 crashes in calculateCXXStateNumbers when this conversion is inlined.
   // Remove once supported clang-cl versions compile both coroutine loops with /O2.
   [[clang::noinline]]
#endif
   auto read_id( const nonblocking_table_reader& reader ) -> int
   {
      return reader.row().get< int >( 0 );
   }

   auto sum_ids( connection& c ) -> task< int >
   {
      auto reader = table_reader::start(
         c.direct(), "COPY samples (id) TO STDOUT" );
      co_await reader.co_ready();

      int total = 0;
      // The final read checks the server response.
      while( co_await reader.co_get_row() ) {
         total += read_id( reader );
      }
      co_return total;
   }

   auto read_chunk( nonblocking_table_reader& reader ) -> task< std::string_view >
   {
      co_return co_await reader.co_get_raw_data();
   }

   auto check_raw( connection& c ) -> task< void >
   {
      auto writer = table_writer::start( c.direct(), "COPY samples FROM STDIN WHERE id > 0" );
      co_await writer.co_ready();
      writer.insert_raw( "0\n-1\n" );
      const auto count = co_await writer.co_finish();
      TEST_ASSERT( count == 0 );

      auto reader = table_reader::start( c.direct(), "COPY (SELECT id FROM samples ORDER BY id) TO STDOUT" );
      co_await reader.co_ready();
      std::string bytes;
      while( true ) {
         const auto data = co_await read_chunk( reader );
         if( data.empty() ) {
            break;
         }
         bytes += data;
      }
      TEST_ASSERT( bytes == "1\n2\n3\n" );
   }

   auto recover_startup( connection& c ) -> task< std::size_t >
   {
      auto writer = table_writer::start( c.direct(), "COPY samples FROM STDIN" );
      expect( [ & ] { writer.insert( 42 ); } );
      co_await writer.co_ready();
      writer.insert( 42 );
      co_return co_await writer.co_finish();
   }

   auto check_cleanup( connection& c ) -> task< void >
   {
      auto reader = table_reader::start( c.direct(), "COPY samples TO STDOUT" );
      co_await reader.co_ready();
      const auto first = co_await reader.co_get_row();
      TEST_ASSERT( first && reader.has_row() );
      co_await reader.co_drain();
      TEST_ASSERT( !reader.has_row() && c.is_idle() );

      const auto tr = co_await c.transaction_start();
      auto writer = table_writer::start( tr, "COPY samples FROM STDIN" );
      co_await writer.co_ready();
      writer.insert( 42 );
      co_await writer.co_abort();
      TEST_ASSERT( c.transaction_status() == transaction_status::error );
      co_await tr->rollback_start();
      const auto total = co_await sum_ids( c );
      TEST_ASSERT( total == 6 );
   }

   auto check_errors( connection& c ) -> task< void >
   {
      auto reader = table_reader::start( c.direct(), "COPY (SELECT 10 / i FROM generate_series(2, 0, -1) i) TO STDOUT" );
      co_await reader.co_ready();
      const auto first = co_await reader.co_get_row();
      TEST_ASSERT( first && ( reader.row().as< int >() == 5 ) );
      try {
         co_await reader.co_drain();
         TEST_FAILED;
      }
      catch( const division_by_zero& ) {
         TEST_ASSERT( c.is_idle() );
      }

      auto writer = table_writer::start( c.direct(), "COPY samples FROM STDIN" );
      co_await writer.co_ready();
      writer.insert_raw( "invalid\n" );
      try {
         (void)co_await writer.co_finish();
         TEST_FAILED;
      }
      catch( const invalid_text_representation& ) {
         TEST_ASSERT( c.is_idle() );
      }
   }

   auto read_one( nonblocking_table_reader& reader ) -> task< bool >
   {
      co_return co_await reader.co_get_row();
   }

   auto start_blocked_reader( connection& c, transaction& blocker )
   {
      blocker.execute( "SELECT pg_advisory_xact_lock(17424, $1::integer)", c.backend_pid() );
      // Send several rows so at least one arrives in full before the lock wait.
      // PostgreSQL 15 can buffer the tail of a single large row until we release the lock.
      auto reader = table_reader::start( c.direct(), "COPY (SELECT i, CASE WHEN i = 33 THEN pg_advisory_xact_lock(17424, pg_backend_pid())::text "
                                                     "ELSE repeat('x', 1024) END FROM generate_series(1, 33) i ORDER BY i) TO STDOUT" );
      TEST_ASSERT( complete_attempt( reader ) );
      TEST_ASSERT( complete_attempt( read_one( reader ) ) && reader.has_row() && ( read_id( reader ) == 1 ) );
      return reader;
   }

   auto read_until_last( nonblocking_table_reader& reader ) -> task< bool >
   {
      while( co_await reader.co_get_row() ) {
         if( read_id( reader ) == 33 ) {
            co_return true;
         }
      }
      co_return false;
   }

   void check_pending_read( connection& c, connection& other )
   {
      const auto blocker = other.transaction();
      auto reader = start_blocked_reader( c, *blocker );
      {
         auto op = read_until_last( reader );
         TEST_ASSERT( !op.poll() && !reader.has_row() );
         auto moved = std::move( op );
         const auto interest = moved.interest();
         TEST_ASSERT( ( interest.socket == c.socket() ) && interest.read );
      }
      // Abandoning a borrowed read leaves the handle with the caller.
      blocker->rollback();
      internal::wait_for_interest( reader.interest(), PQgetCurrentTimeUSec() + 10'000'000 );
      TEST_ASSERT( complete_attempt( read_until_last( reader ) ) );
      TEST_ASSERT( !complete_attempt( read_one( reader ) ) && c.is_idle() );
      expect( [ & ] { return complete_attempt( read_one( reader ) ); } );
   }

   auto read_owned( nonblocking_table_reader reader ) -> task< bool >
   {
      co_return co_await read_until_last( reader );
   }

   auto yield_once() -> task< bool >
   {
      co_await yield();
      co_return true;
   }

   void check_pending_assignment( connection& c, connection& other )
   {
      const auto blocker = other.transaction();
      auto op = read_owned( start_blocked_reader( c, *blocker ) );
      TEST_ASSERT( op.poll( stop_on_yield ).waiting() && op.interest().read );
      auto replacement = yield_once();
      TEST_ASSERT( replacement.poll( stop_on_yield ).yielded() );
      TEST_ASSERT( c.is_open() );
      op = std::move( replacement );
      TEST_ASSERT( !c.is_open() );
      expect( [ & ] { return replacement.poll(); } );  // NOLINT(bugprone-use-after-move)
      TEST_ASSERT( op.poll( stop_on_yield ).value() );
      blocker->rollback();
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto c = connection::create( info );
      c->execute( "CREATE TEMP TABLE samples (id integer)" );
      c->set_poll_callback( []( auto, auto ) -> poll::status { TEST_FAILED; } );
      TEST_ASSERT( complete_attempt( sum_ids( *c ) ) == 0 );
      TEST_ASSERT( complete_attempt( write_ids( *c ) ) == 3 );
      TEST_ASSERT( complete_attempt( sum_ids( *c ) ) == 6 );
      TEST_ASSERT( complete_attempt( check_raw( *c ) ) );
      TEST_ASSERT( complete_attempt( check_cleanup( *c ) ) );
      TEST_ASSERT( complete_attempt( check_errors( *c ) ) );
      TEST_ASSERT( complete_attempt( recover_startup( *c ) ) == 1 );
      TEST_ASSERT( c->is_idle() );
      const auto other = connection::create( info );
      check_pending_read( *c, *other );
      check_pending_assignment( *c, *other );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
