// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/table_row.hpp>

#include <cstddef>
#include <format>
#include <stdexcept>
#include <utility>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/copy_reader_buffer.hpp>

namespace tao::pq
{
   table_row::conversion_guard::conversion_guard( internal::copy_reader_buffer& reader ) noexcept
      : m_owner( reader.m_owner.lock() ),
        m_busy( reader.m_busy ),
        m_previous( std::exchange( m_busy, true ) )
   {}

   void table_row::ensure_column( const std::size_t column ) const
   {
      if( column >= m_columns ) {
         throw std::out_of_range( std::format( "column {} out of range [0, {})", column, m_columns ) );
      }
      m_reader->ensure_row();
   }

   auto table_row::slice( const std::size_t offset, const std::size_t in_columns ) const -> table_row
   {
      if( in_columns == 0 ) {
         throw std::invalid_argument( "slice requires at least one column" );
      }
      if( offset > m_columns || in_columns > m_columns - offset ) {
         throw std::out_of_range( std::format( "slice with offset {} and length {} out of range [0, {})", offset, in_columns, m_columns ) );
      }
      m_reader->ensure_row();
      return { *m_reader, m_offset + offset, in_columns };
   }

   auto table_row::is_null( const std::size_t column ) const -> bool
   {
      return get_nullable( column ) == nullptr;
   }

   auto table_row::get_nullable( const std::size_t column ) const -> const char*
   {
      ensure_column( column );
      return m_reader->m_fields[ m_offset + column ];
   }

   auto table_row::get( const std::size_t column ) const -> const char*
   {
      if( const auto* value = get_nullable( column ) ) {
         return value;
      }
      throw conversion_error( std::format( "unexpected NULL value in COPY column {}", m_offset + column ) );
   }

   auto table_row::at( const std::size_t column ) const -> table_field
   {
      ensure_column( column );
      return { *this, column };
   }

}  // namespace tao::pq
