// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_NONBLOCKING_GUARD_HPP
#define TAO_PQ_INTERNAL_NONBLOCKING_GUARD_HPP

#include <memory>

namespace tao::pq
{
   class connection;

   namespace internal
   {
      // Keep the connection alive until temporary transaction owners have been released.
      class nonblocking_guard final
      {
         const std::shared_ptr< connection > m_connection;
         const bool m_previous;

      public:
         explicit nonblocking_guard( const std::shared_ptr< connection >& c ) noexcept;

         ~nonblocking_guard();

         nonblocking_guard( const nonblocking_guard& ) = delete;
         nonblocking_guard( nonblocking_guard&& ) = delete;
         void operator=( const nonblocking_guard& ) = delete;
         void operator=( nonblocking_guard&& ) = delete;
      };

   }  // namespace internal

}  // namespace tao::pq

#endif
