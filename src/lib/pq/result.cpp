// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result.hpp>

#include <cassert>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/conversion.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/result_traits.hpp>

namespace tao::pq
{
   void result::check_row( const std::size_t row ) const
   {
      if( !( row < m_rows ) ) {
         if( m_rows == 0 ) {
            throw std::out_of_range( std::format( "row {} out of range, result is empty", row ) );
         }
         throw std::out_of_range( std::format( "row {} out of range (0-{})", row, m_rows - 1 ) );
      }
   }

   void result::check_column( const std::size_t column ) const
   {
      internal::check_column( m_columns, column );
   }

   result::result( internal::native_result pgresult )
      : m_pgresult( std::move( pgresult ) ),
        m_columns( PQnfields( m_pgresult.get() ) ),
        m_rows( PQntuples( m_pgresult.get() ) )
   {
      switch( PQresultStatus( m_pgresult.get() ) ) {
         case PGRES_COMMAND_OK:
         case PGRES_TUPLES_OK:
         case PGRES_SINGLE_TUPLE:
         case PGRES_TUPLES_CHUNK:
         case PGRES_PIPELINE_SYNC:
         case PGRES_PIPELINE_ABORTED:
            return;

         case PGRES_EMPTY_QUERY:
            throw pq::error( "unexpected empty query" );

         case PGRES_COPY_IN:
         case PGRES_COPY_OUT:
            std::unreachable();  // LCOV_EXCL_LINE

         default:
            internal::throw_sqlstate( m_pgresult.get() );
      }
   }

   auto result::status() const noexcept -> result_status
   {
      return static_cast< pq::result_status >( PQresultStatus( m_pgresult.get() ) );
   }

   auto result::command_tag() const -> std::string
   {
      return PQcmdStatus( m_pgresult.get() );
   }

   auto result::has_rows_affected() const noexcept -> bool
   {
      const char* str = PQcmdTuples( m_pgresult.get() );
      return str[ 0 ] != '\0';
   }

   auto result::rows_affected() const -> std::size_t
   {
      const char* str = PQcmdTuples( m_pgresult.get() );
      if( str[ 0 ] == '\0' ) {
         throw std::logic_error( "statement does not return affected rows" );
      }
      return result_traits< std::size_t >::from( str );
   }

   void result::expect_rows( const std::size_t expected ) const
   {
      if( size() != expected ) {
         throw result_error( std::format( "unexpected number of rows: expected {}, got {}", expected, size() ) );
      }
   }

   void result::expect_columns( const std::size_t expected ) const
   {
      if( columns() != expected ) {
         throw result_error( std::format( "unexpected number of columns: expected {}, got {}", expected, columns() ) );
      }
   }

   void result::expect_rows_affected( const std::size_t expected ) const
   {
      if( const auto actual = rows_affected(); actual != expected ) {
         throw result_error( std::format( "unexpected number of affected rows: expected {}, got {}", expected, actual ) );
      }
   }

   auto result::parameters() const noexcept -> std::size_t
   {
      return static_cast< std::size_t >( PQnparams( m_pgresult.get() ) );
   }

   auto result::parameter_type( const std::size_t parameter ) const -> oid
   {
      const auto count = parameters();
      if( parameter >= count ) {
         throw std::out_of_range( std::format( "parameter {} out of range [0, {})", parameter, count ) );
      }
      return static_cast< oid >( PQparamtype( m_pgresult.get(), static_cast< int >( parameter ) ) );
   }

   auto result::name( const std::size_t column ) const -> std::string
   {
      check_column( column );
      return PQfname( m_pgresult.get(), static_cast< int >( column ) );
   }

   auto result::type( const std::size_t column ) const -> oid
   {
      check_column( column );
      return static_cast< oid >( PQftype( m_pgresult.get(), static_cast< int >( column ) ) );
   }

   auto result::type_modifier( const std::size_t column ) const -> int
   {
      check_column( column );
      return PQfmod( m_pgresult.get(), static_cast< int >( column ) );
   }

   auto result::table( const std::size_t column ) const -> oid
   {
      check_column( column );
      return static_cast< oid >( PQftable( m_pgresult.get(), static_cast< int >( column ) ) );
   }

   auto result::table_column( const std::size_t column ) const -> int
   {
      check_column( column );
      return PQftablecol( m_pgresult.get(), static_cast< int >( column ) );
   }

   auto result::index_impl( const char* in_name ) const -> std::size_t
   {
      const int column = PQfnumber( m_pgresult.get(), in_name );
      if( column < 0 ) {
         assert( column == -1 );
         throw std::out_of_range( std::format( "column '{}' not found", in_name ) );
      }
      return column;
   }

   auto result::is_null( const std::size_t row, const std::size_t column ) const -> bool
   {
      check_row( row );
      check_column( column );
      return PQgetisnull( m_pgresult.get(), static_cast< int >( row ), static_cast< int >( column ) ) != 0;
   }

   auto result::field_size( const std::size_t row, const std::size_t column ) const -> std::size_t
   {
      check_row( row );
      check_column( column );
      return static_cast< std::size_t >( PQgetlength( m_pgresult.get(), static_cast< int >( row ), static_cast< int >( column ) ) );
   }

   auto result::get_nullable( const std::size_t row, const std::size_t column ) const -> const char*
   {
      if( is_null( row, column ) ) {
         return nullptr;
      }
      return PQgetvalue( m_pgresult.get(), static_cast< int >( row ), static_cast< int >( column ) );
   }

   auto result::get( const std::size_t row, const std::size_t column ) const& -> const char*
   {
      if( const auto* value = get_nullable( row, column ) ) {
         return value;
      }
      internal::conversion_failure{ .message = "unexpected NULL value", .diagnostics = { .row = row, .column = column, .column_name = name( column ) } }.raise();
   }

   auto result::at( const std::size_t row ) const& -> pq::row
   {
      check_row( row );
      return ( *this )[ row ];
   }

}  // namespace tao::pq
