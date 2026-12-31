// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_NATIVE_RESULT_HPP
#define TAO_PQ_INTERNAL_NATIVE_RESULT_HPP

#include <memory>

#include <libpq-fe.h>

namespace tao::pq::internal
{
   struct result_deleter
   {
      void operator()( PGresult* result ) const noexcept
      {
         PQclear( result );
      }
   };

   using native_result = std::unique_ptr< PGresult, result_deleter >;

}  // namespace tao::pq::internal

#endif
