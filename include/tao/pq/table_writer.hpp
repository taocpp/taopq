// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TABLE_WRITER_HPP
#define TAO_PQ_TABLE_WRITER_HPP

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <tao/pq/binary.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/copy_writer_buffer.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/nonblocking_copy.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/statement_type.hpp>
#include <tao/pq/text_type.hpp>
#include <tao/pq/transaction.hpp>

namespace tao::pq
{
   class table_writer final
   {
   private:
      std::shared_ptr< transaction > m_transaction;
      std::string m_buffer;
      std::size_t m_columns = 0;
      bool m_binary = false;
      bool m_busy = false;

      void check_result( internal::deadline end );
      void abort_copy( internal::deadline end );
      void abort_noexcept( internal::deadline end ) noexcept;
      void check_active() const;
      void check_insert( std::size_t columns ) const;
      void write_data( std::string_view data, internal::deadline end );

      template< statement_type S, parameter_type... As >
      table_writer( const std::shared_ptr< transaction >& transaction, const internal::checked_statement< S >& checked, As&&... as )
         : m_transaction( pq::transaction::acquire_guard( transaction ) )
      {
         const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
         const auto end = m_transaction->operation_deadline();
         m_transaction->send_impl( &end, checked.get(), std::forward< As >( as )... );
         check_result( end );
      }

   public:
      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      table_writer( const std::shared_ptr< transaction >& transaction, S&& statement, As&&... as )
         : table_writer( transaction, internal::checked_statement( statement ), std::forward< As >( as )... )
      {}

      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      [[nodiscard]] static auto start( const std::shared_ptr< transaction >& parent, S&& statement, As&&... as ) -> nonblocking_table_writer
      {
         const internal::checked_statement checked( statement );
         nonblocking_table_writer transfer( pq::transaction::acquire_guard( parent ) );
         transfer.guard().send_impl( nullptr, checked.get(), std::forward< As >( as )... );
         transfer.activate();
         return transfer;
      }

      ~table_writer();

      table_writer( const table_writer& ) = delete;
      table_writer( table_writer&& ) = delete;
      void operator=( const table_writer& ) = delete;
      void operator=( table_writer&& ) = delete;

      [[nodiscard]] auto columns() const noexcept -> std::size_t
      {
         return m_columns;
      }

      template< text_type T >
      void insert_raw( T&& data )
      {
         const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
         check_active();
         const auto end = m_transaction->operation_deadline();
         if constexpr( std::is_pointer_v< std::decay_t< T > > ) {
            write_data( internal::checked_text_view( data ), end );
         }
         else {
            write_data( data, end );
         }
      }

      void insert_raw( binary_view data );

      template< parameter_type_direct... As >
         requires( sizeof...( As ) >= 1 )
      void insert( As&&... as )
      {
         const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
         check_insert( ( parameter_traits< std::decay_t< As > >::columns + ... ) );
         const auto end = m_transaction->operation_deadline();
         {
            const internal::callback_guard guard( *m_transaction->m_connection );
            internal::serialize_copy_row( m_buffer, parameter_traits< std::decay_t< As > >( std::forward< As >( as ) )... );
         }
         write_data( m_buffer, end );
      }

      auto commit() -> std::size_t;
      void abort();
   };

}  // namespace tao::pq

#endif
