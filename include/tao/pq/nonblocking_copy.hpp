// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_NONBLOCKING_COPY_HPP
#define TAO_PQ_NONBLOCKING_COPY_HPP

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <tao/pq/binary.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/copy_writer_buffer.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/table_row.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   class transaction;

   namespace internal
   {
      class copy_operation;
   }

   enum class copy_read_status
   {
      pending,
      row,
      done
   };

   class nonblocking_table_reader final
   {
      friend class table_reader;

      std::shared_ptr< internal::copy_operation > m_operation;

      explicit nonblocking_table_reader( const std::shared_ptr< transaction >& guard );
      [[nodiscard]] auto guard() const noexcept -> transaction&;
      void activate() noexcept;

   public:
      nonblocking_table_reader( const nonblocking_table_reader& ) = delete;
      nonblocking_table_reader( nonblocking_table_reader&& ) noexcept = default;
      auto operator=( const nonblocking_table_reader& ) -> nonblocking_table_reader& = delete;
      auto operator=( nonblocking_table_reader&& ) noexcept -> nonblocking_table_reader& = default;
      ~nonblocking_table_reader() = default;

      [[nodiscard]] auto socket() const -> int;
      [[nodiscard]] auto wait_for_write() const -> bool;
      [[nodiscard]] auto poll() -> bool;
      [[nodiscard]] auto columns() const -> std::size_t;

      [[nodiscard]] auto try_get_row() -> copy_read_status;
      [[nodiscard]] auto try_get_raw_data() & -> std::optional< std::string_view >;
      [[nodiscard]] auto parse_row() -> bool;
      [[nodiscard]] auto has_row() const noexcept -> bool;
      [[nodiscard]] auto row() & -> table_row;
      [[nodiscard]] auto fields() const& noexcept -> std::span< const char* const >;
      auto fields() const&& -> std::span< const char* const > = delete;

      [[nodiscard]] auto try_drain() -> bool;
   };

   class nonblocking_table_writer final
   {
      friend class table_writer;

      std::shared_ptr< internal::copy_operation > m_operation;

      explicit nonblocking_table_writer( const std::shared_ptr< transaction >& guard );
      [[nodiscard]] auto guard() const noexcept -> transaction&;
      void activate() noexcept;

      static auto begin_insert( const std::shared_ptr< internal::copy_operation >& op, std::size_t columns ) -> std::pair< connection&, std::string& >;
      static void submit( const std::shared_ptr< internal::copy_operation >& op );
      void write_raw( std::string_view data );

   public:
      nonblocking_table_writer( const nonblocking_table_writer& ) = delete;
      nonblocking_table_writer( nonblocking_table_writer&& ) noexcept = default;
      auto operator=( const nonblocking_table_writer& ) -> nonblocking_table_writer& = delete;
      auto operator=( nonblocking_table_writer&& ) noexcept -> nonblocking_table_writer& = default;
      ~nonblocking_table_writer() = default;

      [[nodiscard]] auto socket() const -> int;
      [[nodiscard]] auto wait_for_write() const -> bool;
      [[nodiscard]] auto poll() -> bool;
      [[nodiscard]] auto columns() const -> std::size_t;

      template< parameter_type_direct... As >
         requires( sizeof...( As ) >= 1 )
      void insert( As&&... as )
      {
         const auto op = m_operation;
         auto [ c, buffer ] = begin_insert( op, ( parameter_traits< std::decay_t< As > >::columns + ... ) );
         {
            const internal::callback_guard guard( c );
            internal::serialize_copy_row( buffer, parameter_traits< std::decay_t< As > >( std::forward< As >( as ) )... );
         }
         submit( op );
      }

      template< text_type T >
      void insert_raw( T&& data )
      {
         if constexpr( std::is_pointer_v< std::decay_t< T > > ) {
            write_raw( internal::checked_text_view( data ) );
         }
         else {
            write_raw( data );
         }
      }

      void insert_raw( binary_view data );
      [[nodiscard]] auto try_commit() -> std::optional< std::size_t >;
      [[nodiscard]] auto try_abort() -> bool;
   };

}  // namespace tao::pq

#endif
