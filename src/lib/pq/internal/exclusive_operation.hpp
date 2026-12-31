// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_EXCLUSIVE_OPERATION_HPP
#define TAO_PQ_INTERNAL_EXCLUSIVE_OPERATION_HPP

#include <cassert>
#include <memory>
#include <stdexcept>
#include <utility>

#include <tao/pq/connection.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/recursion_guard.hpp>

namespace tao::pq::internal
{
   // Destroy the recursion guard before releasing the connection it borrows from.
   struct operation_poll_guard
   {
      nonblocking_guard cleanup;
      recursion_guard read;
   };

   class exclusive_operation final
   {
      std::shared_ptr< connection > m_connection;

   public:
      exclusive_operation() noexcept = default;

      exclusive_operation( const std::shared_ptr< connection >& c, const connection::exclusive_operation_kind kind ) noexcept
      {
         acquire( c, kind );
      }

      ~exclusive_operation()
      {
         if( active() ) {
            m_connection->invalidate();
            m_connection->end_exclusive_operation();
         }
      }

      exclusive_operation( const exclusive_operation& ) = delete;
      exclusive_operation( exclusive_operation&& ) = delete;
      void operator=( const exclusive_operation& ) = delete;
      void operator=( exclusive_operation&& ) = delete;

      void acquire( const std::shared_ptr< connection >& c, const connection::exclusive_operation_kind kind ) noexcept
      {
         assert( c && !active() );
         m_connection = c;
         c->begin_exclusive_operation( kind );
      }

      [[nodiscard]] auto active() const noexcept -> bool
      {
         return m_connection != nullptr;
      }

      [[nodiscard]] auto get() const noexcept -> connection&
      {
         assert( active() );
         return *m_connection;
      }

      [[nodiscard]] auto guard_poll( const char* callback_error, const char* recursion_error ) const -> operation_poll_guard
      {
         auto& c = get();
         if( c.m_dispatching ) {
            throw std::logic_error( callback_error );
         }
         return { nonblocking_guard( m_connection ), recursion_guard( c.m_nonblocking_read, recursion_error ) };
      }

      // Keep the returned guard alive while dropping transaction owners.
      [[nodiscard]] auto release() noexcept -> nonblocking_guard
      {
         assert( active() );
         m_connection->end_exclusive_operation();
         return nonblocking_guard( std::move( m_connection ) );
      }
   };

}  // namespace tao::pq::internal

#endif
