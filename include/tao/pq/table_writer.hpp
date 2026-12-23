// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TABLE_WRITER_HPP
#define TAO_PQ_TABLE_WRITER_HPP

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#if !( defined( __cpp_pack_indexing ) && ( __cplusplus >= 202603L ) )
#include <tuple>
#endif
#include <type_traits>
#include <utility>

#include <tao/pq/binary.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/gen.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/internal/statement.hpp>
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

      template< std::size_t... Os, std::size_t... Is >
      void insert_indexed( std::index_sequence< Os... > /*unused*/,
                           std::index_sequence< Is... > /*unused*/,
                           const auto&... ts )
      {
         m_buffer.clear();
#if defined( __cpp_pack_indexing ) && ( __cplusplus >= 202603L )
         ( ( ts...[ Os ].template copy_to< Is >( m_buffer ), m_buffer += '\t' ), ... );
#else
         const auto tuple = std::tie( ts... );
         ( ( std::get< Os >( tuple ).template copy_to< Is >( m_buffer ), m_buffer += '\t' ), ... );
#endif
         m_buffer.back() = '\n';
      }

      template< typename... Ts >
      void insert_traits( const Ts&... ts )
      {
         using gen = internal::gen< Ts::columns... >;
         table_writer::insert_indexed( typename gen::outer_sequence(), typename gen::inner_sequence(), ts... );
      }

      void check_result( internal::deadline end );
      void abort_copy( internal::deadline end );
      void abort_noexcept( internal::deadline end ) noexcept;
      void check_active() const;
      void check_insert( std::size_t columns ) const;
      void write_data( std::string_view data );

      template< statement_type S, parameter_type... As >
      table_writer( const std::shared_ptr< transaction >& transaction, const internal::checked_statement< S >& checked, As&&... as )
         : m_transaction( pq::transaction::acquire_guard( transaction ) )
      {
         const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
         const auto end = m_transaction->operation_deadline();
         m_transaction->send_impl( checked.get(), std::forward< As >( as )... );
         check_result( end );
      }

   public:
      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      table_writer( const std::shared_ptr< transaction >& transaction, S&& statement, As&&... as )
         : table_writer( transaction, internal::checked_statement( statement ), std::forward< As >( as )... )
      {}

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
         if constexpr( std::is_pointer_v< std::decay_t< T > > ) {
            write_data( internal::checked_text_view( data ) );
         }
         else {
            write_data( data );
         }
      }

      void insert_raw( binary_view data );

      template< parameter_type_direct... As >
         requires( sizeof...( As ) >= 1 )
      void insert( As&&... as )
      {
         const internal::recursion_guard operation( m_busy, "recursive COPY writer operation" );
         check_insert( ( parameter_traits< std::decay_t< As > >::columns + ... ) );
         {
            const internal::callback_guard guard( *m_transaction->connection() );
            insert_traits( parameter_traits< std::decay_t< As > >( std::forward< As >( as ) )... );
         }
         write_data( m_buffer );
      }

      auto commit() -> std::size_t;
      void abort();
   };

}  // namespace tao::pq

#endif
