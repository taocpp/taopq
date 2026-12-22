// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_SQL_DIAGNOSTICS_HPP
#define TAO_PQ_SQL_DIAGNOSTICS_HPP

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include <libpq-fe.h>

namespace tao::pq
{
   namespace internal
   {
      [[noreturn]] void throw_sqlstate( std::shared_ptr< const PGresult > result );
   }

   class sql_diagnostics
   {
   public:
      struct fields
      {
         std::optional< std::string > severity;
         std::optional< std::string > severity_localized;

         std::optional< std::string > message_primary;
         std::optional< std::string > detail;
         std::optional< std::string > hint;

         // PostgreSQL reports one-based character positions.
         std::optional< std::size_t > statement_position;
         std::optional< std::size_t > internal_position;
         std::optional< std::string > internal_query;
         std::optional< std::string > context;

         std::optional< std::string > schema_name;
         std::optional< std::string > table_name;
         std::optional< std::string > column_name;
         std::optional< std::string > datatype_name;
         std::optional< std::string > constraint_name;

         std::optional< std::string > source_file;
         std::optional< std::size_t > source_line;
         std::optional< std::string > source_function;
      };

      sql_diagnostics() = default;
      explicit sql_diagnostics( fields values );

      [[nodiscard]] auto severity() const -> std::optional< std::string >;
      [[nodiscard]] auto severity_localized() const -> std::optional< std::string >;
      [[nodiscard]] auto message_primary() const -> std::optional< std::string >;
      [[nodiscard]] auto detail() const -> std::optional< std::string >;
      [[nodiscard]] auto hint() const -> std::optional< std::string >;
      [[nodiscard]] auto statement_position() const noexcept -> std::optional< std::size_t >;
      [[nodiscard]] auto internal_position() const noexcept -> std::optional< std::size_t >;
      [[nodiscard]] auto internal_query() const -> std::optional< std::string >;
      [[nodiscard]] auto context() const -> std::optional< std::string >;
      [[nodiscard]] auto schema_name() const -> std::optional< std::string >;
      [[nodiscard]] auto table_name() const -> std::optional< std::string >;
      [[nodiscard]] auto column_name() const -> std::optional< std::string >;
      [[nodiscard]] auto datatype_name() const -> std::optional< std::string >;
      [[nodiscard]] auto constraint_name() const -> std::optional< std::string >;
      [[nodiscard]] auto source_file() const -> std::optional< std::string >;
      [[nodiscard]] auto source_line() const noexcept -> std::optional< std::size_t >;
      [[nodiscard]] auto source_function() const -> std::optional< std::string >;

   private:
      friend void internal::throw_sqlstate( std::shared_ptr< const PGresult > result );
      explicit sql_diagnostics( std::shared_ptr< const PGresult > result ) noexcept;

      [[nodiscard]] auto text( int code, std::optional< std::string > fields::* member ) const -> std::optional< std::string >;
      [[nodiscard]] auto number( int code, std::optional< std::size_t > fields::* member ) const noexcept -> std::optional< std::size_t >;

      std::shared_ptr< const PGresult > m_result;
      std::shared_ptr< const fields > m_fields;
   };

}  // namespace tao::pq

#endif
