// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_FIELD_HPP
#define TAO_PQ_FIELD_HPP

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include <tao/pq/null.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq
{
   class result;
   class row;

   class field final
   {
   private:
      friend class row;

      const result* m_result;
      std::size_t m_row;
      std::size_t m_offset;
      std::size_t m_columns;
      std::size_t m_column;

      field( const row& source, std::size_t column ) noexcept;
      [[nodiscard]] auto row_view() const noexcept -> row;

   public:
      [[nodiscard]] auto name() const -> std::string;
      [[nodiscard]] auto type() const -> oid;
      [[nodiscard]] auto type_modifier() const -> int;
      [[nodiscard]] auto table() const -> oid;
      [[nodiscard]] auto table_column() const -> int;
      [[nodiscard]] auto index() const noexcept -> std::size_t;

      [[nodiscard]] auto is_null() const -> bool;
      [[nodiscard]] auto size() const -> std::size_t;
      [[nodiscard]] auto view() const -> std::string_view;
      [[nodiscard]] auto get() const -> const char*;

      template< result_type T >
         requires( result_traits_size< T > == 1 )
      [[nodiscard]] auto as() const -> T;  // implemented in row.hpp

      template< result_type T >
         requires( result_traits_size< T > == 1 && result_type< std::optional< T > > )
      [[nodiscard]] auto optional() const
      {
         return as< std::optional< T > >();
      }

      [[nodiscard]] auto operator==( null_t /*unused*/ ) const
      {
         return is_null();
      }
   };

}  // namespace tao::pq

#endif
