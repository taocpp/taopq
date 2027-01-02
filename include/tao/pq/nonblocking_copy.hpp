// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_NONBLOCKING_COPY_HPP
#define TAO_PQ_NONBLOCKING_COPY_HPP

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <tao/pq/binary.hpp>
#include <tao/pq/cancel_handle.hpp>
#include <tao/pq/copy_read_status.hpp>
#include <tao/pq/internal/borrowed_operation.hpp>
#include <tao/pq/internal/copy_writer_buffer.hpp>
#include <tao/pq/socket_interest.hpp>
#include <tao/pq/table_row.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   class connection;
   class transaction;

   namespace internal
   {
      class copy_operation;
      struct statement;

      struct copy_insert_context
      {
         const connection& c;
         std::string& buffer;
      };
   }  // namespace internal

   class nonblocking_table_reader final
   {
      friend class table_reader;

      std::unique_ptr< internal::copy_operation > m_operation;

      nonblocking_table_reader( const std::shared_ptr< transaction >& parent, internal::statement statement );

      [[nodiscard]] auto poll_row() -> std::optional< bool >
      {
         const auto status = try_get_row();
         if( status == copy_read_status::pending ) {
            return std::nullopt;
         }
         return status == copy_read_status::row;
      }

   public:
      nonblocking_table_reader( const nonblocking_table_reader& ) = delete;
      nonblocking_table_reader( nonblocking_table_reader&& ) noexcept;
      auto operator=( const nonblocking_table_reader& ) -> nonblocking_table_reader& = delete;
      auto operator=( nonblocking_table_reader&& ) noexcept -> nonblocking_table_reader&;
      ~nonblocking_table_reader();

      [[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> bool;
      [[nodiscard]] auto columns() const -> std::size_t;

      [[nodiscard]] auto try_get_row() & -> copy_read_status;
      [[nodiscard]] auto try_get_raw_data() & -> std::optional< std::string_view >;
      [[nodiscard]] auto parse_row() & -> bool;
      [[nodiscard]] auto has_row() const noexcept -> bool;
      [[nodiscard]] auto row() const& -> table_row;
      auto row() const&& -> table_row = delete;

      [[nodiscard]] auto try_drain() & -> bool;

      [[nodiscard]] auto co_ready() & noexcept
      {
         return internal::borrowed_operation< nonblocking_table_reader, &nonblocking_table_reader::poll >( *this );
      }

      [[nodiscard]] auto co_get_row() & noexcept
      {
         return internal::borrowed_operation< nonblocking_table_reader, &nonblocking_table_reader::poll_row >( *this );
      }

      [[nodiscard]] auto co_get_raw_data() & noexcept
      {
         return internal::borrowed_operation< nonblocking_table_reader, &nonblocking_table_reader::try_get_raw_data >( *this );
      }

      [[nodiscard]] auto co_drain() & noexcept
      {
         return internal::borrowed_operation< nonblocking_table_reader, &nonblocking_table_reader::try_drain >( *this );
      }
   };

   class nonblocking_table_writer final
   {
      friend class table_writer;

      std::unique_ptr< internal::copy_operation > m_operation;

      nonblocking_table_writer( const std::shared_ptr< transaction >& parent, internal::statement statement );

      auto begin_insert( std::optional< std::size_t > columns = std::nullopt ) -> internal::copy_insert_context;
      void submit();

   public:
      nonblocking_table_writer( const nonblocking_table_writer& ) = delete;
      nonblocking_table_writer( nonblocking_table_writer&& ) noexcept;
      auto operator=( const nonblocking_table_writer& ) -> nonblocking_table_writer& = delete;
      auto operator=( nonblocking_table_writer&& ) noexcept -> nonblocking_table_writer&;
      ~nonblocking_table_writer();

      [[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
      [[nodiscard]] auto interest() const -> socket_interest;
      [[nodiscard]] auto poll() & -> bool;
      [[nodiscard]] auto columns() const -> std::size_t;

      template< typename... As >
         requires internal::copy_parameters< As... >
      void insert( As&&... as ) &
      {
         auto [ c, buffer ] = begin_insert( internal::copy_columns< As... > );
         internal::serialize_copy_row( c, buffer, std::forward< As >( as )... );
         submit();
      }

      template< text_type T >
      void insert_raw( T&& data ) &
      {
         auto& buffer = begin_insert().buffer;
         buffer.assign( internal::copy_input_view( data ) );
         submit();
      }

      void insert_raw( binary_view data ) &;
      [[nodiscard]] auto try_finish() & -> std::optional< std::size_t >;
      [[nodiscard]] auto try_abort() & -> bool;

      [[nodiscard]] auto co_ready() & noexcept
      {
         return internal::borrowed_operation< nonblocking_table_writer, &nonblocking_table_writer::poll >( *this );
      }

      [[nodiscard]] auto co_finish() & noexcept
      {
         return internal::borrowed_operation< nonblocking_table_writer, &nonblocking_table_writer::try_finish >( *this );
      }

      [[nodiscard]] auto co_abort() & noexcept
      {
         return internal::borrowed_operation< nonblocking_table_writer, &nonblocking_table_writer::try_abort >( *this );
      }
   };

}  // namespace tao::pq

#endif
