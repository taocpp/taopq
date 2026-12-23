// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TABLE_READER_HPP
#define TAO_PQ_TABLE_READER_HPP

#include <cstddef>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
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
#include <tao/pq/statement_type.hpp>
#include <tao/pq/table_row.hpp>
#include <tao/pq/transaction.hpp>

namespace tao::pq
{
   class table_reader final : private internal::copy_reader_buffer
   {
   private:
      std::shared_ptr< transaction > m_transaction;

      void check_result( internal::deadline end );
      void check_text_format() const;
      [[nodiscard]] auto get_row_impl() -> bool;
      [[nodiscard]] auto read_data() -> std::string_view;

      template< statement_type S, parameter_type... As >
      table_reader( const std::shared_ptr< transaction >& transaction, const internal::checked_statement< S >& checked, As&&... as )
         : m_transaction( pq::transaction::acquire_guard( transaction ) )
      {
         const auto end = m_transaction->operation_deadline();
         m_transaction->send_impl( &end, checked.get(), std::forward< As >( as )... );
         check_result( end );
         m_busy = false;
      }

   public:
      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      table_reader( const std::shared_ptr< transaction >& transaction, S&& statement, As&&... as )
         : table_reader( transaction, internal::checked_statement( statement ), std::forward< As >( as )... )
      {}

      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      [[nodiscard]] static auto start( const std::shared_ptr< transaction >& parent, S&& statement, As&&... as ) -> nonblocking_table_reader
      {
         const internal::checked_statement checked( statement );
         nonblocking_table_reader transfer( pq::transaction::acquire_guard( parent ) );
         transfer.guard().send_impl( nullptr, checked.get(), std::forward< As >( as )... );
         transfer.activate();
         return transfer;
      }

      ~table_reader();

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

      template< typename T >
         requires self_contained_result_type< typename T::value_type >
      [[nodiscard]] auto as_container() -> T
      {
         const internal::recursion_guard operation( m_busy, "recursive COPY reader operation" );
         check_text_format();
         internal::check_columns< typename T::value_type >( m_columns, "table_reader" );
         T nrv;
         while( get_row_impl() ) {
            nrv.insert( nrv.end(), row().as< typename T::value_type >() );
         }
         return nrv;
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::vector< Ts... >::value_type >
      [[nodiscard]] auto vector()
      {
         return as_container< std::vector< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::list< Ts... >::value_type >
      [[nodiscard]] auto list()
      {
         return as_container< std::list< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::set< Ts... >::value_type >
      [[nodiscard]] auto set()
      {
         return as_container< std::set< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::multiset< Ts... >::value_type >
      [[nodiscard]] auto multiset()
      {
         return as_container< std::multiset< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::unordered_set< Ts... >::value_type >
      [[nodiscard]] auto unordered_set()
      {
         return as_container< std::unordered_set< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::unordered_multiset< Ts... >::value_type >
      [[nodiscard]] auto unordered_multiset()
      {
         return as_container< std::unordered_multiset< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::map< Ts... >::value_type >
      [[nodiscard]] auto map()
      {
         return as_container< std::map< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::multimap< Ts... >::value_type >
      [[nodiscard]] auto multimap()
      {
         return as_container< std::multimap< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::unordered_map< Ts... >::value_type >
      [[nodiscard]] auto unordered_map()
      {
         return as_container< std::unordered_map< Ts... > >();
      }

      template< typename... Ts >
         requires self_contained_result_type< typename std::unordered_multimap< Ts... >::value_type >
      [[nodiscard]] auto unordered_multimap()
      {
         return as_container< std::unordered_multimap< Ts... > >();
      }
   };

}  // namespace tao::pq

#endif
