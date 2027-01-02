// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/result.hpp>

#include <cassert>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/conversion.hpp>
#include <tao/pq/internal/from_chars.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/result_data.hpp>
#include <tao/pq/oid.hpp>

namespace tao::pq
{
   void result::check_row( const std::size_t row ) const
   {
      if( !( row < size() ) ) {
         if( empty() ) {
            throw std::out_of_range( std::format( "row {} out of range, result is empty", row ) );
         }
         throw std::out_of_range( std::format( "row {} out of range (0-{})", row, size() - 1 ) );
      }
   }

   result::result( internal::native_result pgresult )
      : m_data( std::make_shared< internal::result_data >( std::move( pgresult ) ) )
   {}

   internal::result_data::result_data( native_result pgresult )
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
      return static_cast< pq::result_status >( PQresultStatus( m_data->m_pgresult.get() ) );
   }

   auto result::command_tag() const -> std::string
   {
      return PQcmdStatus( m_data->m_pgresult.get() );
   }

   auto result::has_rows_affected() const noexcept -> bool
   {
      const char* str = PQcmdTuples( m_data->m_pgresult.get() );
      return str[ 0 ] != '\0';
   }

   auto result::rows_affected() const -> std::size_t
   {
      const char* str = PQcmdTuples( m_data->m_pgresult.get() );
      if( str[ 0 ] == '\0' ) {
         throw std::logic_error( "statement does not return affected rows" );
      }
      // The command count is protocol metadata, independent of application result traits.
      try {
         return internal::from_chars< std::size_t >( str );
      }
      catch( internal::conversion_failure& e ) {
         e.raise();
      }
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
      return static_cast< std::size_t >( PQnparams( m_data->m_pgresult.get() ) );
   }

   auto result::parameter_type( const std::size_t parameter ) const -> oid
   {
      const auto count = parameters();
      if( parameter >= count ) {
         throw std::out_of_range( std::format( "parameter {} out of range [0, {})", parameter, count ) );
      }
      return static_cast< oid >( PQparamtype( m_data->m_pgresult.get(), static_cast< int >( parameter ) ) );
   }

   auto internal::result_data::name( const std::size_t column ) const -> const char*
   {
      internal::check_column( m_columns, column );
      return PQfname( m_pgresult.get(), static_cast< int >( column ) );
   }

   auto internal::result_data::type( const std::size_t column ) const -> oid
   {
      internal::check_column( m_columns, column );
      return static_cast< oid >( PQftype( m_pgresult.get(), static_cast< int >( column ) ) );
   }

   auto internal::result_data::type_modifier( const std::size_t column ) const -> int
   {
      internal::check_column( m_columns, column );
      return PQfmod( m_pgresult.get(), static_cast< int >( column ) );
   }

   auto internal::result_data::table( const std::size_t column ) const -> oid
   {
      internal::check_column( m_columns, column );
      return static_cast< oid >( PQftable( m_pgresult.get(), static_cast< int >( column ) ) );
   }

   auto internal::result_data::table_column( const std::size_t column ) const -> int
   {
      internal::check_column( m_columns, column );
      return PQftablecol( m_pgresult.get(), static_cast< int >( column ) );
   }

   auto internal::result_data::find_column_impl( const char* in_name ) const -> std::optional< std::size_t >
   {
      const int column = PQfnumber( m_pgresult.get(), in_name );
      if( column < 0 ) {
         assert( column == -1 );
         return std::nullopt;
      }
      return column;
   }

   auto internal::result_data::find_column_exact( const std::string_view in_name, const std::size_t offset, const std::size_t count ) const -> std::optional< std::size_t >
   {
      for( std::size_t i = 0; i < count; ++i ) {
         if( in_name == name( offset + i ) ) {
            return i;
         }
      }
      return std::nullopt;
   }

   auto result::is_null( const std::size_t row, const std::size_t column ) const -> bool
   {
      return at( row ).is_null( column );
   }

   auto result::get( const std::size_t row, const std::size_t column ) const& -> const char*
   {
      return at( row ).get( column );
   }

   auto result::at( const std::size_t row ) const& -> pq::row
   {
      check_row( row );
      return ( *this )[ row ];
   }

}  // namespace tao::pq
