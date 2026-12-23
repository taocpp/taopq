// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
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
      return row_view().name( m_column );
   }

   auto field::type() const -> oid
   {
      return row_view().type( m_column );
   }

   auto field::type_modifier() const -> int
   {
      return row_view().type_modifier( m_column );
   }

   auto field::table() const -> oid
   {
      return row_view().table( m_column );
   }

   auto field::table_column() const -> int
   {
      return row_view().table_column( m_column );
   }

   auto field::index() const noexcept -> std::size_t
   {
      return m_column;
   }

   auto field::is_null() const -> bool
   {
      return row_view().is_null( m_column );
   }

   auto field::size() const -> std::size_t
   {
      return row_view().field_size( m_column );
   }

   auto field::view() const -> std::string_view
   {
      return { get(), size() };
   }

   auto field::get() const -> const char*
   {
      return row_view().get( m_column );
   }

}  // namespace tao::pq
