// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/row.hpp>

#include <cassert>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include <libpq-fe.h>

#include <tao/pq/exact_name.hpp>
#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/conversion.hpp>
#include <tao/pq/internal/result_data.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq
{
   void row::ensure_column( const std::size_t column ) const
   {
      internal::check_column( m_columns, column );
   }

   auto row::slice( const std::size_t offset, const std::size_t in_columns ) const -> row
   {
      assert( m_result );
      internal::check_slice( m_columns, offset, in_columns );
      return { *m_result, m_row, m_offset + offset, in_columns };
   }

   auto row::name( const std::size_t column ) const -> std::string
   {
      ensure_column( column );
      assert( m_result );
      return m_result->name( m_offset + column );
   }

   auto row::type( const std::size_t column ) const -> oid
   {
      ensure_column( column );
      assert( m_result );
      return m_result->type( m_offset + column );
   }

   auto row::type_modifier( const std::size_t column ) const -> int
   {
      ensure_column( column );
      assert( m_result );
      return m_result->type_modifier( m_offset + column );
   }

   auto row::table( const std::size_t column ) const -> oid
   {
      ensure_column( column );
      assert( m_result );
      return m_result->table( m_offset + column );
   }

   auto row::table_column( const std::size_t column ) const -> int
   {
      ensure_column( column );
      assert( m_result );
      return m_result->table_column( m_offset + column );
   }

   auto row::find_column_impl( const char* in_name ) const -> std::optional< std::size_t >
   {
      assert( m_result );
      const auto n = m_result->find_column_impl( in_name );
      if( !n ) {
         return std::nullopt;
      }
      if( *n >= m_offset ) {
         if( ( *n - m_offset ) < m_columns ) {
            return *n - m_offset;
         }
      }
      else {
         // The first match precedes the slice. Search for duplicates using the name
         // libpq resolved so that quoting and case folding still apply.
         return m_result->find_column_exact( m_result->name( *n ), m_offset, m_columns );
      }
      return std::nullopt;
   }

   auto row::find_column( const exact_name& name ) const -> std::optional< std::size_t >
   {
      assert( m_result );
      return m_result->find_column_exact( name.m_name, m_offset, m_columns );
   }

   auto row::is_null( const std::size_t column ) const -> bool
   {
      ensure_column( column );
      assert( m_result );
      return PQgetisnull( m_result->m_pgresult.get(), static_cast< int >( m_row ), static_cast< int >( m_offset + column ) ) != 0;
   }

   auto internal::result_input::view() const noexcept -> std::string_view
   {
      if( source ) {
         return { data, source->field_size_unchecked( column ) };
      }
      return data;
   }

   auto row::field_size_unchecked( const std::size_t column ) const noexcept -> std::size_t
   {
      assert( m_result && ( column < m_columns ) );
      return static_cast< std::size_t >( PQgetlength( m_result->m_pgresult.get(), static_cast< int >( m_row ), static_cast< int >( m_offset + column ) ) );
   }

   auto row::get_nullable( const std::size_t column ) const -> const char*
   {
      if( is_null( column ) ) {
         return nullptr;
      }
      return PQgetvalue( m_result->m_pgresult.get(), static_cast< int >( m_row ), static_cast< int >( m_offset + column ) );
   }

   auto row::get( const std::size_t column ) const -> const char*
   {
      if( const auto* value = get_nullable( column ) ) {
         return value;
      }
      internal::conversion_failure( "unexpected NULL value", { .row = m_row, .column = m_offset + column, .column_name = name( column ) } ).raise();
   }

   auto row::at( const std::size_t column ) const -> field
   {
      ensure_column( column );
      return { *this, column };
   }

}  // namespace tao::pq
