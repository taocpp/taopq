// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../connection_info.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   // In a larger event loop, register these interests and a timer instead.
   void wait_for_socket( const int socket, const bool read, const bool write, const pg_usec_time_t deadline )
   {
      const auto ready = PQsocketPoll( socket, read, write, deadline );
      if( ready < 0 ) {
         throw std::runtime_error( "socket wait failed" );
      }
      if( ready == 0 || PQgetCurrentTimeUSec() >= deadline ) {
         throw std::runtime_error( "deadline expired" );
      }
   }

   auto connect_to_database( const pg_usec_time_t deadline ) -> std::shared_ptr< tao::pq::connection >
   {
      auto attempt = tao::pq::connection::connect_start( connection_info() );
      while( true ) {
         const bool write = attempt.wait_for_write();
         wait_for_socket( attempt.socket(), !write, write, deadline );
         if( auto c = attempt.poll() ) {
            return c;
         }
      }
   }
   void wait_for_copy( const auto& transfer, const pg_usec_time_t deadline )
   {
      wait_for_socket( transfer.socket(), true, transfer.wait_for_write(), deadline );
   }

   void create_table( tao::pq::transaction& tr, const pg_usec_time_t deadline )
   {
      tr.send( "CREATE TEMP TABLE samples (id integer, label text)" );
      auto& c = *tr.connection();
      while( true ) {
         const bool write = c.flush();
         if( tr.try_get_result() ) {
            return;
         }
         wait_for_socket( c.socket(), true, write, deadline );
         c.consume_input();
      }
   }

   auto write_rows( const std::shared_ptr< tao::pq::transaction >& tr, const pg_usec_time_t deadline ) -> std::size_t
   {
      auto writer = tao::pq::table_writer::start( tr, "COPY samples FROM STDIN" );
      while( !writer.poll() ) {
         wait_for_copy( writer, deadline );
      }
      for( int i = 1; i <= 100000; ++i ) {
         writer.insert( i, "sample " + std::to_string( i ) );
         // Resume the same insertion on backpressure. Never submit the row twice.
         while( !writer.poll() ) {
            wait_for_copy( writer, deadline );
         }
      }
      while( true ) {
         if( const auto count = writer.try_commit() ) {
            return *count;
         }
         wait_for_copy( writer, deadline );
      }
   }

   auto read_rows( const std::shared_ptr< tao::pq::transaction >& tr, const pg_usec_time_t deadline ) -> std::size_t
   {
      auto reader = tao::pq::table_reader::start( tr, "COPY (SELECT id, label FROM samples ORDER BY id) TO STDOUT" );
      while( !reader.poll() ) {
         wait_for_copy( reader, deadline );
      }
      std::size_t count = 0;
      while( true ) {
         switch( reader.try_get_row() ) {
            case tao::pq::copy_read_status::pending:
               wait_for_copy( reader, deadline );
               break;
            case tao::pq::copy_read_status::row: {
               const auto [ id, label ] = reader.row().pair< std::size_t, std::string >();
               ++count;
               if( id != count || label != "sample " + std::to_string( id ) ) {
                  throw std::runtime_error( "unexpected sample" );
               }
               break;
            }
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
      const auto tr = connect_to_database( deadline )->direct();
      create_table( *tr, deadline );
      const auto written = write_rows( tr, deadline );
      const auto read = read_rows( tr, deadline );
      std::cout << written << " rows written, " << read << " rows read\n";
      return written == 100000 && written == read ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
