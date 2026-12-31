// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TRANSACTION_OPTIONS_HPP
#define TAO_PQ_TRANSACTION_OPTIONS_HPP

#include <optional>

#include <tao/pq/access_mode.hpp>
#include <tao/pq/isolation_level.hpp>

namespace tao::pq
{
   struct transaction_options
   {
      isolation_level isolation = isolation_level::default_isolation_level;
      access_mode access = access_mode::default_access_mode;
      std::optional< bool > deferrable = std::nullopt;
   };

}  // namespace tao::pq

#endif
