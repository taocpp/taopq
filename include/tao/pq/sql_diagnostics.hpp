// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_SQL_DIAGNOSTICS_HPP
#define TAO_PQ_SQL_DIAGNOSTICS_HPP

#include <cstddef>
#include <optional>
#include <string>

namespace tao::pq
{
   struct sql_diagnostics
   {
      std::optional< std::string > severity = std::nullopt;
      std::optional< std::string > severity_localized = std::nullopt;

      std::optional< std::string > message_primary = std::nullopt;
      std::optional< std::string > detail = std::nullopt;
      std::optional< std::string > hint = std::nullopt;

      // PostgreSQL reports one-based character positions.
      std::optional< std::size_t > statement_position = std::nullopt;
      std::optional< std::size_t > internal_position = std::nullopt;
      std::optional< std::string > internal_query = std::nullopt;
      std::optional< std::string > context = std::nullopt;

      std::optional< std::string > schema_name = std::nullopt;
      std::optional< std::string > table_name = std::nullopt;
      std::optional< std::string > column_name = std::nullopt;
      std::optional< std::string > datatype_name = std::nullopt;
      std::optional< std::string > constraint_name = std::nullopt;

      std::optional< std::string > source_file = std::nullopt;
      std::optional< std::size_t > source_line = std::nullopt;
      std::optional< std::string > source_function = std::nullopt;
   };

}  // namespace tao::pq

#endif
