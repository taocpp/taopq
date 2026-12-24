// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TABLE_FIELD_HPP
#define TAO_PQ_TABLE_FIELD_HPP

#include <cstddef>
#include <optional>
#include <string_view>

#include <tao/pq/null.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq
{
   namespace internal
   {
      class copy_operation;
      struct copy_reader_buffer;
   }  // namespace internal

   class table_row;

   class table_field final
   {
   private:
      friend class table_row;

      internal::copy_reader_buffer* m_reader;
      std::size_t m_offset;
      std::size_t m_columns;
      std::size_t m_column;

      table_field( const table_row& source, std::size_t column ) noexcept;
      [[nodiscard]] auto row_view() const noexcept -> table_row;

   public:
      [[nodiscard]] auto index() const noexcept -> std::size_t;

      [[nodiscard]] auto is_null() const -> bool;
      [[nodiscard]] auto size() const -> std::size_t;
      [[nodiscard]] auto view() const -> std::string_view;
      [[nodiscard]] auto get() const -> const char*;

      template< internal::result_type_for< table_row > T >
         requires( result_traits_size< T > == 1 )
      [[nodiscard]] auto as() const -> T;  // implemented in table_row.hpp

      template< result_type T >
         requires( result_traits_size< T > == 1 && internal::result_type_for< std::optional< T >, table_row > )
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
