// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

// Drive three connections on one thread. A waits for a lock held by B.
// B streams query results while C reads COPY rows. Once both streams finish,
// B rolls back to release the lock. Waiting for A alone would stall all three.

#include "../attempt.hpp"
#include "query.hpp"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <tao/pq.hpp>

namespace
{
   using namespace multiplexed;
   using namespace tao::pq;

   auto connect_three( const pg_usec_time_t deadline )
   {
      const auto* connection_string = std::getenv( "TAOPQ_CONNECTION_STRING" );
      const auto* info = connection_string ? connection_string : "";
      const auto start = [ & ] {
         check_deadline( deadline );
         return connection::connect_start( info );
      };
      std::array attempts{ start(), start(), start() };
      std::array< std::shared_ptr< connection >, 3 > sessions;
      std::array opening{ operation{ deadline }, operation{ deadline }, operation{ deadline } };
      while( next_turn( { &opening[ 0 ], &opening[ 1 ], &opening[ 2 ] } ) ) {
         for( std::size_t i = 0; i < opening.size(); ++i ) {
            if( opening[ i ].ready() ) {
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
      }
      return sessions;
   }

   void run()
   {
      const auto deadline = PQgetCurrentTimeUSec() + 10'000'000;
      const auto [ a, b, c ] = connect_three( deadline );
      check_deadline( deadline );
      const auto owner = complete( b->transaction_start(), deadline );
      constexpr int lock_group = 17427;
      check_deadline( deadline );
      owner->send( "SELECT pg_advisory_xact_lock($1, pg_backend_pid())", lock_group );
      operation lock{ deadline };
      while( next_turn( { &lock } ) ) {
         (void)read_result( lock, *owner );
      }

      // A waits for B. Keep servicing B and C until both streams finish.
      const auto waiter = a->direct();
      check_deadline( deadline );
      waiter->send( "SELECT pg_advisory_xact_lock($1, $2)", lock_group, b->backend_pid() );
      constexpr int row_count = 100000;
      check_deadline( deadline );
      owner->send( "SELECT generate_series(1, $1)", row_count );
      owner->set_chunk_mode( 128 );
      // PostgreSQL does not accept query parameters inside COPY. Use a fixed test series.
      check_deadline( deadline );
      auto reader = table_reader::start( c->direct(), "COPY (SELECT generate_series(1, 100000)) TO STDOUT" );
      operation blocked{ deadline };
      operation stream{ deadline };
      operation copy{ deadline };
      int streamed = 0;
      int copied = 0;
      bool started = false;
      while( !( stream.finished && copy.finished ) && next_turn( { &blocked, &stream, &copy } ) ) {
         if( read_result( blocked, *waiter ) ) {
            throw std::runtime_error( "lock released too early" );
         }
         if( const auto result = read_result( stream, *owner ) ) {
            for( const auto& row : *result ) {
               if( row.as< int >() != ++streamed ) {
                  throw std::runtime_error( "unexpected streamed row" );
               }
            }
         }
         if( copy.ready() ) {
            if( !started ) {
               check_deadline( deadline );
               started = reader.poll();
               if( !started ) {
                  copy.wait( reader.interest() );
                  continue;
               }
            }
            // Yield after a bounded batch, even if libpq still has rows.
            for( int i = 0; i < 128; ++i ) {
               check_deadline( deadline );
               const auto status = reader.try_get_row();
               if( status == copy_read_status::pending ) {
                  copy.wait( reader.interest() );
                  break;
               }
               if( status == copy_read_status::done ) {
                  copy.finish();
                  break;
               }
               if( reader.row().as< int >() != ++copied ) {
                  throw std::runtime_error( "unexpected COPY row" );
               }
            }
         }
      }

      // Rolling back the read-only work releases B's transaction-level lock.
      check_deadline( deadline );
      auto rollback = owner->rollback_start();
      operation release{ deadline };
      while( next_turn( { &blocked, &release } ) ) {
         if( release.ready() ) {
            if( rollback.poll() ) {
               release.finish();
            }
            else {
               release.wait( rollback.interest() );
            }
         }
         (void)read_result( blocked, *waiter );
      }
      if( ( streamed != row_count ) || ( copied != row_count ) ) {
         throw std::runtime_error( "incomplete transfer" );
      }
      std::cout << "Streamed " << streamed << " rows, copied " << copied << " rows and acquired the lock.\n";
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
