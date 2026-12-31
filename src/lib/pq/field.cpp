// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/field.hpp>

#include <cstddef>
#include <string>
#include <string_view>

#include <tao/pq/oid.hpp>
#include <tao/pq/row.hpp>

namespace tao::pq
{
   auto field::name() const -> std::string
   {
      return m_row.name( m_column );
   }

   auto field::type() const -> oid
   {
      return m_row.type( m_column );
   }

   auto field::type_modifier() const -> int
   {
      return m_row.type_modifier( m_column );
   }

   auto field::table() const -> oid
   {
      return m_row.table( m_column );
   }

   auto field::table_column() const -> int
   {
      return m_row.table_column( m_column );
   }

   auto field::index() const noexcept -> std::size_t
   {
      return m_column;
   }

   auto field::is_null() const -> bool
   {
      return m_row.is_null( m_column );
   }

   auto field::size() const -> std::size_t
   {
      m_row.ensure_column( m_column );
      return m_row.field_size_unchecked( m_column );
   }

   auto field::view() const -> std::string_view
   {
      const auto* value = get();
      return { value, m_row.field_size_unchecked( m_column ) };
   }

   auto field::get() const -> const char*
   {
      return m_row.get( m_column );
   }

}  // namespace tao::pq
