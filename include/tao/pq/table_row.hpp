// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TABLE_ROW_HPP
#define TAO_PQ_TABLE_ROW_HPP

#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <tuple>
#include <utility>

#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/view_iterator.hpp>
#include <tao/pq/is_aggregate.hpp>
#include <tao/pq/null.hpp>
#include <tao/pq/result_traits.hpp>
#include <tao/pq/result_traits_optional.hpp>
#include <tao/pq/result_traits_pair.hpp>
#include <tao/pq/result_traits_tuple.hpp>

namespace tao::pq
{
   namespace internal
   {
      class copy_operation;
      struct copy_reader_buffer;
   }  // namespace internal

   class table_reader;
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
      [[nodiscard]] auto as() const -> T;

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

   class table_row final
   {
   private:
      friend class table_field;
      friend class table_reader;
      friend class nonblocking_table_reader;

      // Conversions may nest inside another conversion or a container collection.
      class conversion_guard
      {
         std::shared_ptr< internal::copy_operation > m_owner;
         bool& m_busy;
         const bool m_previous;

      public:
         explicit conversion_guard( internal::copy_reader_buffer& reader ) noexcept;

         ~conversion_guard()
         {
            m_busy = m_previous;
         }

         conversion_guard( const conversion_guard& ) = delete;
         conversion_guard( conversion_guard&& ) = delete;
         void operator=( const conversion_guard& ) = delete;
         void operator=( conversion_guard&& ) = delete;
      };

      internal::copy_reader_buffer* m_reader = nullptr;
      std::size_t m_offset = 0;
      std::size_t m_columns = 0;

      table_row() = default;

      table_row( internal::copy_reader_buffer& in_reader, const std::size_t in_offset, const std::size_t in_columns ) noexcept
         : m_reader( &in_reader ),
           m_offset( in_offset ),
           m_columns( in_columns )
      {}

      void ensure_column( const std::size_t column ) const;
      [[nodiscard]] auto get_nullable( std::size_t column ) const -> const char*;

   public:
      [[nodiscard]] auto slice( const std::size_t offset, const std::size_t in_columns ) const -> table_row;

      [[nodiscard]] auto columns() const noexcept -> std::size_t
      {
         return m_columns;
      }

      using value_type = table_field;
      using size_type = std::size_t;
      using difference_type = std::ptrdiff_t;

      using reference = value_type;
      using const_reference = value_type;

      using const_iterator = internal::view_iterator< table_row, value_type >;
      using iterator = const_iterator;
      using const_reverse_iterator = internal::reverse_view_iterator< table_row, value_type >;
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
         const conversion_guard operation( *m_reader );
         if constexpr( requires { result_traits< T >::null(); } ) {
            if( const auto* value = get_nullable( column ) ) {
               return result_traits< T >::from( value );
            }
            return result_traits< T >::null();
         }
         else {
            return result_traits< T >::from( get( column ) );
         }
      }

      template< result_type_composite T >
         requires internal::result_type_for< T, table_row >
      [[nodiscard]] auto get( const std::size_t column ) const -> T
      {
         const conversion_guard operation( *m_reader );
         return result_traits< T >::from( slice( column, result_traits_size< T > ) );
      }

      template< result_type T >
         requires internal::result_type_for< std::optional< T >, table_row >
      [[nodiscard]] auto optional( const std::size_t column ) const
      {
         return get< std::optional< T > >( column );
      }

      template< internal::result_type_for< table_row > T >
      [[nodiscard]] auto as() const -> T
      {
         internal::check_columns< T >( m_columns, "table_row/slice" );
         return get< T >( 0 );
      }

      template< typename T >
         requires( is_aggregate_result< T > && internal::result_type_for< T, table_row > )
      [[nodiscard]] operator T() const
      {
         return as< T >();
      }

      template< result_type T >
         requires internal::result_type_for< std::optional< T >, table_row >
      [[nodiscard]] auto optional() const
      {
         return as< std::optional< T > >();
      }

      template< result_type T, result_type U >
         requires internal::result_type_for< std::pair< T, U >, table_row >
      [[nodiscard]] auto pair() const
      {
         return as< std::pair< T, U > >();
      }

      template< result_type... Ts >
         requires internal::result_type_for< std::tuple< Ts... >, table_row >
      [[nodiscard]] auto tuple() const
      {
         return as< std::tuple< Ts... > >();
      }

      [[nodiscard]] auto at( const std::size_t column ) const -> table_field;

      [[nodiscard]] auto operator[]( const std::size_t column ) const noexcept -> table_field
      {
         return { *this, column };
      }
   };

   inline table_field::table_field( const table_row& source, const std::size_t column ) noexcept
      : m_reader( source.m_reader ),
        m_offset( source.m_offset ),
        m_columns( source.m_columns ),
        m_column( column )
   {}

   inline auto table_field::row_view() const noexcept -> table_row
   {
      return { *m_reader, m_offset, m_columns };
   }

   template< internal::result_type_for< table_row > T >
      requires( result_traits_size< T > == 1 )
   auto table_field::as() const -> T
   {
      return row_view().get< T >( m_column );
   }

}  // namespace tao::pq

template<>
inline constexpr bool std::ranges::enable_borrowed_range< tao::pq::table_row > = true;

template<>
inline constexpr bool std::ranges::enable_view< tao::pq::table_row > = true;

#endif
