// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TABLE_FIELD_HPP
#define TAO_PQ_TABLE_FIELD_HPP

#include <cstddef>
#include <optional>
#include <utility>

#include <tao/pq/null.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq
{
   class table_reader;
   class table_row;

   class table_field
   {
   private:
      friend class table_row;

      table_reader* m_reader = nullptr;
      std::size_t m_offset = 0;
      std::size_t m_columns = 0;
      std::size_t m_column = 0;

      table_field() = default;

      table_field( const table_row& source, std::size_t column ) noexcept;
      [[nodiscard]] auto row_view() const noexcept -> table_row;

   public:
      [[nodiscard]] auto index() const noexcept -> std::size_t;

      [[nodiscard]] auto is_null() const -> bool;
      [[nodiscard]] auto get() const -> const char*;

      template< result_type T >
         requires( result_traits_size< T > == 1 )
      [[nodiscard]] auto as() const -> T;  // implemented in table_row.hpp

      template< result_type T >
         requires( result_traits_size< T > == 1 )
      [[nodiscard]] auto optional() const
      {
         return as< std::optional< T > >();
      }

      [[nodiscard]] auto operator==( null_t /*unused*/ ) const
      {
         return is_null();
      }

      friend void swap( table_field& lhs, table_field& rhs ) noexcept
      {
         std::swap( lhs.m_reader, rhs.m_reader );
         std::swap( lhs.m_offset, rhs.m_offset );
         std::swap( lhs.m_columns, rhs.m_columns );
         std::swap( lhs.m_column, rhs.m_column );
      }
   };

}  // namespace tao::pq

#endif
