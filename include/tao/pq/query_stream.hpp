// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_QUERY_STREAM_HPP
#define TAO_PQ_QUERY_STREAM_HPP

#include <optional>
#include <utility>

#include <tao/pq/cancel_handle.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   struct stream_options
   {
      int rows_per_chunk = 0;
   };

   class query_stream final
   {
      friend class transaction;

      query_attempt m_query;

      explicit query_stream( query_attempt&& query ) noexcept
         : m_query( std::move( query ) )
      {}

   public:
      [[nodiscard]] auto make_cancel_handle() const -> cancel_handle
      {
         return m_query.make_cancel_handle();
      }

      [[nodiscard]] auto interest() const -> socket_interest
      {
         return m_query.interest();
      }

      [[nodiscard]] auto poll_next() -> std::optional< result >
      {
         return m_query.poll();
      }

      [[nodiscard]] auto next() & noexcept;
   };

   namespace internal
   {
      // Keep poll() private so single-result helpers cannot consume a chunk.
      class stream_next final
      {
         friend class pq::query_stream;
         template< typename >
         friend class task_awaiter;

         query_stream& m_stream;

         explicit stream_next( query_stream& stream ) noexcept
            : m_stream( stream )
         {}

         // The awaiter can move the operation, but a task cannot return it.
         stream_next( stream_next&& ) noexcept = default;

         [[nodiscard]] auto poll() -> std::optional< result >
         {
            return m_stream.poll_next();
         }

         [[nodiscard]] auto interest() const -> socket_interest
         {
            return m_stream.interest();
         }

      public:
         stream_next( const stream_next& ) = delete;
         void operator=( const stream_next& ) = delete;
         void operator=( stream_next&& ) = delete;
         ~stream_next() = default;
      };

   }  // namespace internal

   inline auto query_stream::next() & noexcept
   {
      return internal::stream_next( *this );
   }

}  // namespace tao::pq

#endif
