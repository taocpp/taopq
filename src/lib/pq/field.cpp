// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/field.hpp>

#include <cstddef>
#include <string>

#include <tao/pq/row.hpp>

namespace tao::pq
{
   auto field::name() const -> std::string
   {
      return row_view().name( m_column );
   }

   auto field::index() const noexcept -> std::size_t
   {
      return m_column;
   }

   auto field::is_null() const -> bool
   {
      return row_view().is_null( m_column );
   }

   auto field::get() const -> const char*
   {
      return row_view().get( m_column );
   }

}  // namespace tao::pq
