// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_NOTICE_HPP
#define TAO_PQ_NOTICE_HPP

#include <optional>
#include <string>

#include <tao/pq/sql_diagnostics.hpp>

namespace tao::pq
{
   struct notice
   {
      std::string message;
      std::optional< std::string > sqlstate;
      sql_diagnostics diagnostics;
   };

}  // namespace tao::pq

#endif
