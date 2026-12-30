// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "../attempt.hpp"

#include <cstddef>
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
   constexpr int row_count = 100'000;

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

      for( int i = 1; i <= row_count; ++i ) {
         check_deadline( deadline );
         writer.insert( i, "sample " + std::to_string( i ) );

         // Finish this insertion before submitting the next row.
         complete( writer, deadline );
      }

      // Sending the last row does not finish COPY. Wait for the server count.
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

      // Keep reading through the final server response, even after the last row.
      std::size_t count = 0;
      while( true ) {
         check_deadline( deadline );
         const auto status = reader.try_get_row();
         if( status == tao::pq::copy_read_status::pending ) {
            wait_for_socket( reader.interest(), deadline );
            continue;
         }
         if( status == tao::pq::copy_read_status::done ) {
            return count;
         }

         const auto [ id, label ] = reader.row().pair< std::size_t, std::string >();
         ++count;
         if( ( id != count ) || ( label != ( "sample " + std::to_string( id ) ) ) ) {
            throw std::runtime_error( "unexpected sample" );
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
      return ( ( written == row_count ) && ( written == read ) ) ? EXIT_SUCCESS : EXIT_FAILURE;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
