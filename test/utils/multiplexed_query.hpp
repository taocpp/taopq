// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_MULTIPLEXED_QUERY_HPP
#define SRC_TEST_MULTIPLEXED_QUERY_HPP

#include "../../example/poll.hpp"

#include <optional>
#include <utility>

#include <tao/pq.hpp>

namespace multiplexed
{
   // Process at most one result per turn. Leave the operation runnable after
   // a chunk, since the next result may already be buffered inside libpq.
   inline auto read_ready_result( operation& op, tao::pq::transaction& tr ) -> std::optional< tao::pq::result >
   {
      auto& c = *tr.connection();
      if( std::exchange( op.notified, false ) ) {
         c.consume_input();
      }

      const bool write = !c.try_flush();
      auto result = tr.try_get_result();

      if( !result ) {
         op.wait( { c.socket(), true, write } );
      }
      else if( result->status() == tao::pq::result_status::tuples_ok ) {
         op.finish();
      }
      return result;
   }

   // Keep the early return separate so GCC 16 can elide the move of the
   // populated optional. Moving a result shares ownership of the PGresult.
   inline auto read_result( operation& op, tao::pq::transaction& tr ) -> std::optional< tao::pq::result >
   {
      if( !op.ready() ) {
         return std::nullopt;
      }
      return read_ready_result( op, tr );
   }
}  // namespace multiplexed

#endif
