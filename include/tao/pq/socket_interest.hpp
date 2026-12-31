// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_SOCKET_INTEREST_HPP
#define TAO_PQ_SOCKET_INTEREST_HPP

namespace tao::pq
{
   struct socket_interest
   {
      int socket;
      bool read;
      bool write;
   };

}  // namespace tao::pq

#endif
