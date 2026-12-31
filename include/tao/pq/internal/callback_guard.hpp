// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_CALLBACK_GUARD_HPP
#define TAO_PQ_INTERNAL_CALLBACK_GUARD_HPP

namespace tao::pq
{
   class connection;

   namespace internal
   {
      // Logging may nest inside another callback, e.g. during notice delivery.
      class callback_guard final
      {
         bool& m_active;
         const bool m_previous;

      public:
         explicit callback_guard( const connection& c ) noexcept;

         ~callback_guard()
         {
            m_active = m_previous;
         }

         callback_guard( const callback_guard& ) = delete;
         callback_guard( callback_guard&& ) = delete;
         void operator=( const callback_guard& ) = delete;
         void operator=( callback_guard&& ) = delete;
      };

   }  // namespace internal

}  // namespace tao::pq

#endif
