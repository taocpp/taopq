// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

// Stream a query and read COPY rows on two connections from one thread.

#include "../poll.hpp"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace multiplexed;
   using namespace tao::pq;

   constexpr int batch_size = 128;
   constexpr int row_count = 100'000;

   auto connect_two( const pg_usec_time_t deadline )
   {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto* info = connection_string ? connection_string : "";

      const auto start = [ & ] {
         check_deadline( deadline );
         return connection::connect_start( info );
      };

      // Start both connections before waiting for either one.
      std::array attempts{ start(), start() };
      std::array< std::shared_ptr< connection >, 2 > sessions;
      std::array opening{ operation{ deadline }, operation{ deadline } };

      while( next_turn( { &opening[ 0 ], &opening[ 1 ] } ) ) {
         for( std::size_t i = 0; i < opening.size(); ++i ) {
            if( !opening[ i ].ready() ) {
               continue;
            }

            check_deadline( deadline );
            sessions[ i ] = attempts[ i ].poll();
            if( sessions[ i ] ) {
               opening[ i ].finish();
            }
            else {
               opening[ i ].wait( attempts[ i ].interest() );
            }
         }
      }
      return sessions;
   }

   void read_chunk( operation& stream, query_stream& query, int& streamed )
   {
      check_deadline( stream.deadline );
      const auto result = query.poll_next();
      if( !result ) {
         stream.wait( query.interest() );
         return;
      }
      if( result->status() == result_status::tuples_ok ) {
         stream.finish();
         return;
      }

      // Stay runnable after a chunk. The next result may already be buffered.
      for( const int value : result->iter< int >() ) {
         if( value != ++streamed ) {
            throw std::runtime_error( "unexpected streamed row" );
         }
      }
   }

   void read_copy_batch( operation& copy, nonblocking_table_reader& reader, bool& started, int& copied )
   {
      // After startup, resume with try_get_row() even when waiting for
      // the final COPY response. Calling poll() then would throw.
      if( !started ) {
         check_deadline( copy.deadline );
         started = reader.poll();
         if( !started ) {
            copy.wait( reader.interest() );
            return;
         }
      }

      // Yield after a bounded batch, even if libpq still has rows.
      for( int i = 0; i < batch_size; ++i ) {
         check_deadline( copy.deadline );
         const auto status = reader.try_get_row();
         if( status == copy_read_status::pending ) {
            copy.wait( reader.interest() );
            return;
         }
         if( status == copy_read_status::done ) {
            copy.finish();
            return;
         }

         if( reader.row().as< int >() != ++copied ) {
            throw std::runtime_error( "unexpected COPY row" );
         }
      }
   }

   void run()
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      const auto [ query_connection, copy_connection ] = connect_two( deadline );

      check_deadline( deadline );
      auto query = query_connection->stream_start( { .rows_per_chunk = batch_size }, "SELECT generate_series(1, $1)", row_count );

      // PostgreSQL does not accept query parameters inside COPY. Use a fixed series.
      check_deadline( deadline );
      auto reader = table_reader::start( copy_connection->direct(), "COPY (SELECT generate_series(1, 100000)) TO STDOUT" );

      operation stream{ deadline };
      operation copy{ deadline };
      int streamed = 0;
      int copied = 0;
      bool started = false;

      // Give each ready operation one turn, even if the other has buffered data.
      while( next_turn( { &stream, &copy } ) ) {
         if( stream.ready() ) {
            read_chunk( stream, query, streamed );
         }
         if( copy.ready() ) {
            read_copy_batch( copy, reader, started, copied );
         }
      }

      if( ( streamed != row_count ) || ( copied != row_count ) ) {
         throw std::runtime_error( "incomplete transfer" );
      }
      std::cout << "Streamed " << streamed << " rows and copied " << copied << " rows.\n";
   }
}  // namespace

auto main() -> int
{
   try {
      run();
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
