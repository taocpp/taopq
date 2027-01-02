// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_ROW_HPP
#define TAO_PQ_ROW_HPP

#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>

#include <tao/pq/exact_name.hpp>
#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/view_iterator.hpp>
#include <tao/pq/null.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/result_traits.hpp>
#include <tao/pq/result_traits_optional.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   class result;
   class field;

   namespace internal
   {
      class result_data;
   }  // namespace internal

   class row final
   {
   private:
      friend class field;
      friend struct internal::result_input;
      friend class internal::result_data;

      template< result_type_direct T, internal::result_row Row >
      friend auto internal::convert_field( Row, std::size_t ) -> T;

      const internal::result_data* m_result = nullptr;
      std::size_t m_row = 0;
      std::size_t m_offset = 0;
      std::size_t m_columns = 0;

      row() = default;

      row( const internal::result_data& in_result, const std::size_t in_row, const std::size_t in_offset, const std::size_t in_columns ) noexcept
         : m_result( &in_result ),
           m_row( in_row ),
           m_offset( in_offset ),
           m_columns( in_columns )
      {}

      void ensure_column( const std::size_t column ) const;
      [[nodiscard]] auto find_column_impl( const char* in_name ) const -> std::optional< std::size_t >;
      [[nodiscard]] auto field_size_unchecked( std::size_t column ) const noexcept -> std::size_t;
      [[nodiscard]] auto get_nullable( std::size_t column ) const -> const char*;

   public:
      [[nodiscard]] auto slice( const std::size_t offset, const std::size_t in_columns ) const -> row;

      [[nodiscard]] auto columns() const noexcept -> std::size_t
      {
         return m_columns;
      }

      [[nodiscard]] auto name( const std::size_t column ) const -> std::string;
      [[nodiscard]] auto type( std::size_t column ) const -> oid;
      [[nodiscard]] auto type_modifier( std::size_t column ) const -> int;
      [[nodiscard]] auto table( std::size_t column ) const -> oid;
      [[nodiscard]] auto table_column( std::size_t column ) const -> int;

      template< text_type T >
      [[nodiscard]] auto find_column( T&& in_name ) const -> std::optional< std::size_t >
      {
         return find_column_impl( internal::checked_text( in_name ).c_str() );
      }

      [[nodiscard]] auto find_column( const exact_name& name ) const -> std::optional< std::size_t >;

      template< text_type T >
      [[nodiscard]] auto index( T&& in_name ) const -> std::size_t
      {
         const auto name = internal::checked_text( in_name );
         return internal::require_column( find_column_impl( name.c_str() ), name.c_str() );
      }

      [[nodiscard]] auto index( const exact_name& name ) const -> std::size_t
      {
         return internal::require_column( find_column( name ), name.m_name.c_str() );
      }

      using value_type = field;
      using size_type = std::size_t;
      using difference_type = std::ptrdiff_t;

      using reference = value_type;
      using const_reference = value_type;

      using const_iterator = internal::view_iterator< row, value_type >;
      using iterator = const_iterator;
      using const_reverse_iterator = internal::reverse_view_iterator< row, value_type >;
      using reverse_iterator = const_reverse_iterator;

      friend const_iterator;
      friend const_reverse_iterator;

      [[nodiscard]] auto begin() const noexcept -> const_iterator
      {
         return { *this, 0 };
      }

      [[nodiscard]] auto end() const noexcept -> const_iterator
      {
         return { *this, static_cast< difference_type >( m_columns ) };
      }

      [[nodiscard]] auto cbegin() const noexcept
      {
         return begin();
      }

      [[nodiscard]] auto cend() const noexcept
      {
         return end();
      }

      [[nodiscard]] auto rbegin() const noexcept -> const_reverse_iterator
      {
         return const_reverse_iterator( end() );
      }

      [[nodiscard]] auto rend() const noexcept -> const_reverse_iterator
      {
         return const_reverse_iterator( begin() );
      }

      [[nodiscard]] auto crbegin() const noexcept
      {
         return rbegin();
      }

      [[nodiscard]] auto crend() const noexcept
      {
         return rend();
      }

      [[nodiscard]] auto is_null( const std::size_t column ) const -> bool;
      [[nodiscard]] auto get( const std::size_t column ) const -> const char*;

      template< result_type_direct T >
      [[nodiscard]] auto get( const std::size_t column ) const -> T
      {
         return internal::convert_field< T >( *this, column );
      }

      template< result_type_composite T >
      [[nodiscard]] auto get( const std::size_t column ) const -> T
      {
         return internal::convert_composite< T >( *this, column );
      }

      template< internal::optional_result_for< row > T >
      [[nodiscard]] auto optional( const std::size_t column ) const
      {
         return get< std::optional< T > >( column );
      }

      template< result_type T >
      [[nodiscard]] auto as() const -> T
      {
         internal::check_columns< T >( m_columns, "row/slice" );
         return get< T >( 0 );
      }

      template< internal::optional_result_for< row > T >
      [[nodiscard]] auto optional() const
      {
         return as< std::optional< T > >();
      }

      [[nodiscard]] auto at( const std::size_t column ) const -> field;

      [[nodiscard]] auto operator[]( const std::size_t column ) const noexcept -> field;

      template< text_type T >
      [[nodiscard]] auto at( T&& in_name ) const -> field;

      [[nodiscard]] auto at( const exact_name& name ) const -> field;

      template< text_type T >
      [[nodiscard]] auto operator[]( T&& in_name ) const -> field;

      [[nodiscard]] auto operator[]( const exact_name& name ) const -> field;
   };

   class field final
   {
   private:
      friend class row;

      row m_row;
      std::size_t m_column;

      field( const row& source, const std::size_t column ) noexcept
         : m_row( source ),
           m_column( column )
      {}

   public:
      [[nodiscard]] auto name() const -> std::string;
      [[nodiscard]] auto type() const -> oid;
      [[nodiscard]] auto type_modifier() const -> int;
      [[nodiscard]] auto table() const -> oid;
      [[nodiscard]] auto table_column() const -> int;
      [[nodiscard]] auto index() const noexcept -> std::size_t;

      [[nodiscard]] auto is_null() const -> bool;
      [[nodiscard]] auto size() const -> std::size_t;
      [[nodiscard]] auto view() const -> std::string_view;
      [[nodiscard]] auto get() const -> const char*;

      template< result_type T >
         requires( result_traits_size< T > == 1 )
      [[nodiscard]] auto as() const -> T
      {
         return m_row.get< T >( m_column );
      }

      template< internal::optional_field_for< row > T >
      [[nodiscard]] auto optional() const
      {
         return as< std::optional< T > >();
      }

      [[nodiscard]] auto operator==( null_t /*unused*/ ) const
      {
         return is_null();
      }
   };

   inline auto row::operator[]( const std::size_t column ) const noexcept -> field
   {
      return { *this, column };
   }

   template< text_type T >
   auto row::at( T&& in_name ) const -> field
   {
      // row::index does the necessary checks, so we forward to operator[]
      return ( *this )[ row::index( in_name ) ];
   }

   template< text_type T >
   auto row::operator[]( T&& in_name ) const -> field
   {
      return ( *this )[ row::index( in_name ) ];
   }

   inline auto row::at( const exact_name& name ) const -> field
   {
      return ( *this )[ index( name ) ];
   }

   inline auto row::operator[]( const exact_name& name ) const -> field
   {
      return ( *this )[ index( name ) ];
   }

}  // namespace tao::pq

template<>
inline constexpr bool std::ranges::enable_borrowed_range< tao::pq::row > = true;

template<>
inline constexpr bool std::ranges::enable_view< tao::pq::row > = true;

#endif
