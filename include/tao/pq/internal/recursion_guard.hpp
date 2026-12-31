// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_RECURSION_GUARD_HPP
#define TAO_PQ_INTERNAL_RECURSION_GUARD_HPP

#include <stdexcept>

namespace tao::pq::internal
{
   class recursion_guard
   {
      bool& m_active;

   public:
      recursion_guard( bool& active, const char* message )
         : m_active( active )
      {
         if( m_active ) {
            throw std::logic_error( message );
         }
         m_active = true;
      }

      ~recursion_guard()
      {
         m_active = false;
      }

      recursion_guard( const recursion_guard& ) = delete;
      recursion_guard( recursion_guard&& ) = delete;
      void operator=( const recursion_guard& ) = delete;
      void operator=( recursion_guard&& ) = delete;
   };

}  // namespace tao::pq::internal

#endif
