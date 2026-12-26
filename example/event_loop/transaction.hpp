// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_EXAMPLE_EVENT_LOOP_TRANSACTION_HPP
#define TAOPQ_EXAMPLE_EVENT_LOOP_TRANSACTION_HPP

#include "../attempt.hpp"

#include <exception>
#include <iostream>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   void finish( tao::pq::connection& c, tao::pq::transaction_finish_attempt attempt, const pg_usec_time_t deadline )
   {
      while( true ) {
         // Once submitted, let the attempt report its outcome even on expiry.
         if( expired( deadline ) ) {
            c.close();
         }
         if( attempt.poll() ) {
            return;
         }
         try {
            wait_for_socket( attempt.interest(), deadline );
         }
         catch( ... ) {
            // Give the attempt a chance to report a confirmed or uncertain COMMIT.
            c.close();
            (void)attempt.poll();
            return;
         }
      }
   }

   void commit( tao::pq::transaction& tr, const pg_usec_time_t deadline )
   {
      const auto c = tr.connection();
      check_deadline( deadline );
      finish( *c, tr.commit_start(), deadline );
   }

   void rollback_after_error( tao::pq::transaction& tr, const pg_usec_time_t deadline )
   {
      // A completed commit attempt has already released the transaction.
      if( const auto c = tr.connection(); c && c->is_open() ) {
         try {
            check_deadline( deadline );
            finish( *c, tr.rollback_start(), deadline );
         }
         catch( ... ) {
            c->close();  // No cleanup grace period. Preserve the original error.
         }
      }
   }

   void deallocate_after_commit( tao::pq::connection& c, const tao::pq::prepared& id, const pg_usec_time_t deadline )
   {
      if( !c.is_open() ) {
         return;
      }
      if( expired( deadline ) ) {
         c.close();
         return;
      }
      try {
         complete( c.deallocate_start( id ), deadline );
      }
      catch( const std::exception& e ) {
         // Optional cleanup cannot change the confirmed commit.
         c.close();
         std::cerr << "Prepared statement cleanup failed after commit. Session closed. " << e.what() << '\n';
      }
   }
}  // namespace

#endif
