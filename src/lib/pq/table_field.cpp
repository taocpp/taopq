// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_field.hpp>

#include <cstddef>
#include <string_view>

#include <tao/pq/table_row.hpp>

namespace tao::pq
{
   auto table_field::index() const noexcept -> std::size_t
   {
      return m_column;
   }

   auto table_field::is_null() const -> bool
   {
      return row_view().is_null( m_column );
   }

   auto table_field::size() const -> std::size_t
   {
      if( const auto* value = row_view().get_nullable( m_column ) ) {
         return std::char_traits< char >::length( value );
      }
      return 0;
   }

   auto table_field::view() const -> std::string_view
   {
      return get();
   }

   auto table_field::get() const -> const char*
   {
      return row_view().get( m_column );
   }

}  // namespace tao::pq
