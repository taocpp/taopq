// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_BORROWED_OPERATION_HPP
#define TAO_PQ_INTERNAL_BORROWED_OPERATION_HPP

#include <tao/pq/socket_interest.hpp>

namespace tao::pq::internal
{
   // Only the awaiter may move and poll a single step of a longer operation.
   template< typename Handle, auto Step >
   class borrowed_operation final
   {
      friend Handle;
      template< typename >
      friend class task_awaiter;

      Handle& m_handle;

      explicit borrowed_operation( Handle& handle ) noexcept
         : m_handle( handle )
      {}

      borrowed_operation( borrowed_operation&& ) noexcept = default;

      [[nodiscard]] auto poll()
      {
         return ( m_handle.*Step )();
      }

      [[nodiscard]] auto interest() const -> socket_interest
      {
         return m_handle.interest();
      }

   public:
      borrowed_operation( const borrowed_operation& ) = delete;
      void operator=( const borrowed_operation& ) = delete;
      void operator=( borrowed_operation&& ) = delete;
      ~borrowed_operation() = default;
   };

}  // namespace tao::pq::internal

#endif
