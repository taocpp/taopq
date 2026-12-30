// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TABLE_READER_HPP
#define TAO_PQ_TABLE_READER_HPP

#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/copy_reader_buffer.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/internal/view_iterator.hpp>
#include <tao/pq/nonblocking_copy.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/result_traits.hpp>
#include <tao/pq/result_traits_tuple.hpp>
#include <tao/pq/statement_type.hpp>
#include <tao/pq/table_row.hpp>
#include <tao/pq/transaction.hpp>

namespace tao::pq
{
   class table_reader final : private internal::copy_reader_buffer
   {
   private:
      std::shared_ptr< transaction > m_transaction;

      static void drain_impl( connection& c );
      void check_result( internal::deadline end );
      void check_text_format() const;
      [[nodiscard]] auto get_row_impl() -> bool;
      [[nodiscard]] auto read_data() -> std::string_view;

      template< statement_type S, typename... As >
      table_reader( const std::shared_ptr< transaction >& transaction, const internal::checked_statement< S >& checked, As&&... as )
         : m_transaction( pq::transaction::acquire_guard( transaction ) )
      {
         const auto end = m_transaction->operation_deadline();
         m_transaction->send_impl( &end, checked.get(), std::forward< As >( as )... );
         check_result( end );
         m_busy = false;
      }

   public:
      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      table_reader( const std::shared_ptr< transaction >& transaction, S&& statement, As&&... as )
         : table_reader( transaction, internal::checked_statement( statement ), std::forward< As >( as )... )
      {}

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      [[nodiscard]] static auto start( const std::shared_ptr< transaction >& parent, S&& statement, As&&... as ) -> nonblocking_table_reader
      {
         const internal::checked_statement checked( statement );
         nonblocking_table_reader transfer( pq::transaction::acquire_guard( parent ) );
         transfer.guard().send_impl( nullptr, checked.get(), std::forward< As >( as )... );
         transfer.activate();
         return transfer;
      }

      ~table_reader();

      void drain();
      void cancel();

      table_reader( const table_reader& ) = delete;
      table_reader( table_reader&& ) = delete;
      void operator=( const table_reader& ) = delete;
      void operator=( table_reader&& ) = delete;

      [[nodiscard]] auto columns() const noexcept -> std::size_t
      {
         return m_columns;
      }

      [[nodiscard]] auto get_raw_data() & -> std::string_view;
      [[nodiscard]] auto parse_row() -> bool;

      [[nodiscard]] auto get_row() -> bool;

      [[nodiscard]] auto has_row() const noexcept -> bool
      {
         return m_has_row;
      }

      [[nodiscard]] auto fields() const& noexcept -> std::span< const char* const >
      {
         return { m_fields.get(), m_has_row ? m_columns : 0 };
      }

      auto fields() const&& -> std::span< const char* const > = delete;

      [[nodiscard]] auto row() & -> table_row
      {
         ensure_row();
         return { *this, 0, columns() };
      }

      class const_iterator
      {
         friend class table_reader;

         table_reader* m_reader = nullptr;

         explicit const_iterator( table_reader& reader ) noexcept
            : m_reader( &reader )
         {}

      public:
         using value_type = table_row;
         using difference_type = std::ptrdiff_t;
         using reference = table_row;
         using pointer = internal::arrow_proxy< table_row >;
         using iterator_concept = std::input_iterator_tag;

         const_iterator() = default;

         [[nodiscard]] auto operator*() const -> reference
         {
            if( !m_reader ) {
               throw std::logic_error( "cannot dereference the COPY end iterator" );
            }
            return m_reader->row();
         }

         [[nodiscard]] auto operator->() const -> pointer
         {
            return { **this };
         }

         auto operator++() -> const_iterator&
         {
            if( !m_reader->get_row() ) {
               m_reader = nullptr;
            }
            return *this;
         }

         // Iterator copies share the reader, so saving a copy cannot preserve the previous row.
         void operator++( int )
         {
            ++*this;
         }

         [[nodiscard]] auto operator==( const const_iterator& ) const noexcept -> bool = default;
      };

      [[nodiscard]] auto begin() & -> const_iterator
      {
         return get_row() ? const_iterator( *this ) : end();
      }

      [[nodiscard]] auto end() noexcept -> const_iterator
      {
         return {};
      }

      [[nodiscard]] auto cbegin() &
      {
         return begin();
      }

      [[nodiscard]] auto cend() noexcept
      {
         return end();
      }

      template< internal::result_type_for< table_row > T >
      [[nodiscard]] auto iter() &
      {
         check_text_format();
         internal::check_columns< T >( m_columns, "table_reader" );
         // Deducing the lambda's return type would strip references and top-level cv-qualifiers.
         return std::views::transform( *this, []( const table_row& r ) -> T { return r.get< T >( 0 ); } );
      }

      template< internal::result_element T, internal::result_element U, internal::result_element... Ts >
         requires internal::result_type_for< std::tuple< T, U, Ts... >, table_row >
      [[nodiscard]] auto iter() &
      {
         return iter< std::tuple< T, U, Ts... > >();
      }

      template< typename T >
         requires internal::result_container< T, table_row >
      [[nodiscard]] auto as_container() -> T
      {
         const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
         check_text_format();
         internal::check_columns< typename T::value_type >( m_columns, "table_reader" );
         T nrv;
         while( get_row_impl() ) {
            internal::collect_row( nrv, row() );
         }
         return nrv;
      }

      template< internal::vector_element T, typename... Ts >
         requires internal::result_container< std::vector< T, Ts... >, table_row >
      [[nodiscard]] auto vector() -> std::vector< T, Ts... >
      {
         return as_container< std::vector< T, Ts... > >();
      }

      template< internal::container_object K, internal::mapped_element V, typename... Ts >
         requires internal::result_container< std::map< K, V, Ts... >, table_row >
      [[nodiscard]] auto map() -> std::map< K, V, Ts... >
      {
         return as_container< std::map< K, V, Ts... > >();
      }
   };

}  // namespace tao::pq

#endif
