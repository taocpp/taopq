// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_IS_TASK_HPP
#define TAO_PQ_INTERNAL_IS_TASK_HPP

namespace tao::pq::internal
{
   // The specialization lives in task.hpp so synchronous callers need no coroutine headers.
   template< typename >
   inline constexpr bool is_task = false;

}  // namespace tao::pq::internal

#endif
