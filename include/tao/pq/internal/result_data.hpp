// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_RESULT_DATA_HPP
#define TAO_PQ_INTERNAL_RESULT_DATA_HPP

#include <cstddef>
#include <string>

#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/view_iterator.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/row.hpp>

namespace tao::pq::internal
{
   // Views borrow this stable range so any result sharing it can keep them valid.
   class result_data final
   {
      friend class pq::result;
      friend class pq::row;

      const native_result m_pgresult;
      const std::size_t m_columns;
      const std::size_t m_rows;

      [[nodiscard]] auto name( std::size_t column ) const -> std::string;
      [[nodiscard]] auto type( std::size_t column ) const -> oid;
      [[nodiscard]] auto type_modifier( std::size_t column ) const -> int;
      [[nodiscard]] auto table( std::size_t column ) const -> oid;
      [[nodiscard]] auto table_column( std::size_t column ) const -> int;
      [[nodiscard]] auto index_impl( const char* in_name ) const -> std::size_t;

   public:
      explicit result_data( native_result pgresult );

      [[nodiscard]] auto columns() const noexcept -> std::size_t
      {
         return m_columns;
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         return m_rows;
      }

      [[nodiscard]] auto operator[]( const std::size_t index ) const noexcept -> row
      {
         return { *this, index, 0, m_columns };
      }

      using const_iterator = view_iterator< result_data, row, const result_data* >;
      using const_reverse_iterator = reverse_view_iterator< result_data, row, const result_data* >;

      [[nodiscard]] auto begin() const noexcept -> const_iterator
      {
         return { this, 0 };
      }

      [[nodiscard]] auto end() const noexcept -> const_iterator
      {
         return { this, static_cast< std::ptrdiff_t >( m_rows ) };
      }
   };

}  // namespace tao::pq::internal

#endif
