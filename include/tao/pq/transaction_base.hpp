// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TRANSACTION_BASE_HPP
#define TAO_PQ_TRANSACTION_BASE_HPP

#include <cstddef>
#include <memory>
#include <optional>
#if !( defined( __cpp_pack_indexing ) && ( __cplusplus >= 202603L ) )
#include <tuple>
#endif
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/gen.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/internal/statement.hpp>
#include <tao/pq/parameter.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/statement_type.hpp>

namespace tao::pq
{
   class connection;
   class table_reader;
   class table_writer;

   namespace internal
   {
      class transaction_operation;
   }  // namespace internal

   class transaction_base
      : public std::enable_shared_from_this< transaction_base >
   {
   private:
      std::shared_ptr< pq::connection > m_connection;

      // Only public send() outside pipeline mode transfers a response to this object.
      bool m_pending_result = false;

      friend class connection;
      friend class large_object;
      friend class pipeline;
      friend class table_reader;
      friend class table_writer;
      friend class transaction;
      friend class internal::transaction_operation;

      explicit transaction_base( const std::shared_ptr< pq::connection >& connection ) noexcept;

   public:
      virtual ~transaction_base() = default;

      transaction_base( const transaction_base& ) = delete;
      transaction_base( transaction_base&& ) = delete;
      void operator=( const transaction_base& ) = delete;
      void operator=( transaction_base&& ) = delete;

   private:
      void check_current_transaction() const;
      [[nodiscard]] auto operation_deadline() const -> internal::deadline;
      [[nodiscard]] auto in_pipeline() const noexcept -> bool;
      [[nodiscard]] auto get_execute_result( internal::deadline end ) -> result;

      template< parameter_type... As >
      void send_impl( const internal::deadline* end, internal::statement statement, As&&... as )
      {
         check_current_transaction();
         internal::check_submission( end );
         statement.end = end;
         if constexpr( sizeof...( As ) == 0 ) {
            bind_and_send( statement );
         }
         else {
            const internal::callback_guard guard( *m_connection );
            bind_and_send( statement, std::forward< As >( as )... );
         }
      }

      void check_order() const;
      void check_pending_result( bool allow_sync ) const;

      // Consume a saved or initial result. Only an incomplete nonblocking read returns an empty owner.
      [[nodiscard]] auto read_query_result( internal::native_result result, const internal::deadline* end ) -> internal::native_result;

      void send_params( const internal::statement statement,
                        const int n_params,
                        const Oid types[],
                        const char* const values[],
                        const int lengths[],
                        const int formats[] );

#if defined( __cpp_pack_indexing ) && ( __cplusplus >= 202603L )

      template< std::size_t... Os, std::size_t... Is >
      void send_indexed( const internal::statement statement,
                         std::index_sequence< Os... > /*unused*/,
                         std::index_sequence< Is... > /*unused*/,
                         const auto&... ts )
      {
         const Oid types[] = { std::to_underlying( ts...[ Os ].template type< Is >() )... };
         const char* const values[] = { ts...[ Os ].template value< Is >()... };
         const int lengths[] = { ts...[ Os ].template length< Is >()... };
         const int formats[] = { ts...[ Os ].template format< Is >()... };
         internal::validate_parameter_lengths( sizeof...( Os ), values, lengths, formats );
         send_params( statement, sizeof...( Os ), types, values, lengths, formats );
      }

      template< typename... Ts >
      void send_traits( const internal::statement statement, const Ts&... ts )
      {
         using gen = internal::gen< Ts::columns... >;
         transaction_base::send_indexed( statement, typename gen::outer_sequence(), typename gen::inner_sequence(), ts... );
      }

#else

      template< std::size_t... Os, std::size_t... Is, typename... Ts >
      void send_indexed( const internal::statement statement,
                         std::index_sequence< Os... > /*unused*/,
                         std::index_sequence< Is... > /*unused*/,
                         const std::tuple< Ts... >& tuple )
      {
         const Oid types[] = { std::to_underlying( std::get< Os >( tuple ).template type< Is >() )... };
         const char* const values[] = { std::get< Os >( tuple ).template value< Is >()... };
         const int lengths[] = { std::get< Os >( tuple ).template length< Is >()... };
         const int formats[] = { std::get< Os >( tuple ).template format< Is >()... };
         internal::validate_parameter_lengths( sizeof...( Os ), values, lengths, formats );
         send_params( statement, sizeof...( Os ), types, values, lengths, formats );
      }

      template< typename... Ts >
      void send_traits( const internal::statement statement, const Ts&... ts )
      {
         using gen = internal::gen< Ts::columns... >;
         transaction_base::send_indexed( statement, typename gen::outer_sequence(), typename gen::inner_sequence(), std::tie( ts... ) );
      }

#endif

      void bind_and_send( const internal::statement statement )
      {
         send_params( statement, 0, nullptr, nullptr, nullptr, nullptr );
      }

      template< parameter_type_direct... As >
         requires internal::valid_parameter_count< As... >
      void bind_and_send( const internal::statement statement, As&&... as )
      {
         send_traits( statement, parameter_traits< std::decay_t< As > >( std::forward< As >( as ) )... );
      }

      template< parameter_type... As >
         requires( parameter_type_dynamic< As > || ... )
      void bind_and_send( const internal::statement statement, As&&... as )
      {
         const parameter< PQ_QUERY_PARAM_MAX_LIMIT > p( std::forward< As >( as )... );
         bind_and_send( statement, p );
      }

      template< parameter_type_dynamic A >
      void bind_and_send( const internal::statement statement, A&& p )
      {
         // Logging callbacks may reset or replace the caller's list before libpq reads it.
         if( const auto storage = p.m_storage ) {
            send_params( statement, static_cast< int >( storage->size() ), storage->types.data(), storage->values.data(), storage->lengths.data(), storage->formats.data() );
         }
         else {
            bind_and_send( statement );
         }
      }

   public:
      [[nodiscard]] auto connection() const noexcept -> std::shared_ptr< pq::connection >
      {
         return m_connection;
      }

      template< statement_type S, parameter_type... As >
         requires internal::valid_parameter_count< As... >
      void send( S&& statement, As&&... as )
      {
         const internal::nonblocking_guard cleanup( m_connection );
         const auto keep_alive = shared_from_this();
         const internal::checked_statement checked( statement );
         send_impl( nullptr, checked.get(), std::forward< As >( as )... );
         m_pending_result = !in_pipeline();
      }

      void set_single_row_mode();
      void set_chunk_mode( const int rows );

      [[nodiscard]] auto try_get_result() -> std::optional< result >;
      [[nodiscard]] auto get_result() -> result;
      void consume_pipeline_sync();
   };

}  // namespace tao::pq

#endif
