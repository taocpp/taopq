// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../attempt.hpp"
#include "read_batch.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   void create_table( tao::pq::transaction& tr, const pg_usec_time_t deadline )
   {
      check_deadline( deadline );
      tr.send( "CREATE TEMP TABLE samples (id integer, label text)" );
      auto& c = *tr.connection();
      while( true ) {
         check_deadline( deadline );
         const bool write = !c.try_flush();
         if( tr.try_get_result() ) {
            return;
         }
         wait_for_socket( { c.socket(), true, write }, deadline );
         c.consume_input();
      }
   }

   auto write_rows( const std::shared_ptr< tao::pq::transaction >& tr, const pg_usec_time_t deadline ) -> std::size_t
   {
      check_deadline( deadline );
      auto writer = tao::pq::table_writer::start( tr, "COPY samples (id, label) FROM STDIN" );
      complete( writer, deadline );
      // Produce one small row at a time. For insert_raw(), use bounded input
      // buffers too. Each call copies the entire buffer before it returns.
      for( int i = 1; i <= 100000; ++i ) {
         check_deadline( deadline );
         writer.insert( i, "sample " + std::to_string( i ) );
         // Resume the same insertion on backpressure. Never submit the row twice.
         // Pause the producer until this insertion completes. In a shared loop,
         // also yield between batches even if every poll succeeds immediately.
         complete( writer, deadline );
      }
      while( true ) {
         check_deadline( deadline );
         if( const auto count = writer.try_commit() ) {
            return *count;
         }
         wait_for_socket( writer.interest(), deadline );
      }
   }

   auto read_rows( const std::shared_ptr< tao::pq::transaction >& tr, const pg_usec_time_t deadline ) -> std::size_t
   {
      check_deadline( deadline );
      auto reader = tao::pq::table_reader::start( tr, "COPY (SELECT id, label FROM samples ORDER BY id) TO STDOUT" );
      complete( reader, deadline );
      std::size_t count = 0;
      while( true ) {
         switch( read_batch( reader, count, deadline ) ) {
            case tao::pq::copy_read_status::pending:
               // Only a pending step needs a fresh readiness check.
               wait_for_socket( reader.interest(), deadline );
               break;
            case tao::pq::copy_read_status::row:
               // Batch complete. A shared event loop would post the next batch
               // here. This single-transfer example can resume immediately.
               break;
            case tao::pq::copy_read_status::done:
               return count;
         }
      }
   }
}  // namespace

auto main() -> int
{
   try {
      const auto deadline = PQgetCurrentTimeUSec() + 30'000'000;
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto* info = connection_string ? connection_string : "";
      check_deadline( deadline );
      const auto connection = complete( tao::pq::connection::connect_start( info ), deadline );
      check_deadline( deadline );
      const auto tr = connection->direct();
      create_table( *tr, deadline );
      const auto written = write_rows( tr, deadline );
      const auto read = read_rows( tr, deadline );
      std::cout << written << " rows written, " << read << " rows read\n";
      return ( written == 100000 ) && ( written == read ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
