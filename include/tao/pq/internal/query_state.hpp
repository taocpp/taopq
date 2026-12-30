// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_QUERY_STATE_HPP
#define TAO_PQ_INTERNAL_QUERY_STATE_HPP

#include <cstddef>
#include <memory>
#include <memory_resource>
#include <new>
#include <optional>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/direct_parameter_traits.hpp>
#include <tao/pq/internal/gen.hpp>
#include <tao/pq/internal/native_result.hpp>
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
   class large_object;
   class pipeline;
   class query_attempt;
   struct stream_options;
   class transaction;
   class table_reader;
   class table_writer;

   namespace internal
   {
      class transaction_operation;
      class prepared_operation;

      [[nodiscard]] constexpr auto submission_bytes( const std::size_t columns, const std::size_t bindings ) noexcept -> std::size_t
      {
         constexpr auto column_bytes = sizeof( Oid ) + sizeof( const char* ) + 2 * sizeof( int );
         // The resource aligns each of the four libpq arrays and the owner array.
         return columns * column_bytes + bindings * sizeof( std::shared_ptr< const void > ) + 5 * alignof( std::max_align_t );
      }

      class submission_buffer final
      {
      private:
         static constexpr std::size_t inline_columns = 16;

         struct deleter
         {
            void operator()( void* p ) const noexcept
            {
               ::operator delete( p );
            }
         };

         alignas( std::max_align_t ) std::byte m_local[ submission_bytes( inline_columns, inline_columns ) ];
         std::unique_ptr< void, deleter > m_heap;
         std::pmr::monotonic_buffer_resource m_resource;

      public:
         basic_parameter_storage< std::pmr::polymorphic_allocator< std::byte > > storage{ &m_resource };

         submission_buffer( std::size_t columns, std::size_t bindings );
      };

      class query_state
      {
      private:
         std::shared_ptr< pq::connection > m_connection;

         // A prepared attempt retains the enclosing transaction through this
         // pointer. A pipeline has no transaction subobject and cannot prepare.
         pq::transaction* const m_owner;

         // Only public send() outside pipeline mode transfers a response to this object.
         bool m_pending_result = false;

         friend class pq::connection;
         friend class pq::large_object;
         friend class pq::pipeline;
         friend class pq::query_attempt;
         friend class pq::table_reader;
         friend class pq::table_writer;
         friend class pq::transaction;
         friend class transaction_operation;
         friend class prepared_operation;

         explicit query_state( const std::shared_ptr< pq::connection >& connection, pq::transaction* owner ) noexcept;

         ~query_state() = default;

         query_state( const query_state& ) = delete;
         query_state( query_state&& ) = delete;
         void operator=( const query_state& ) = delete;
         void operator=( query_state&& ) = delete;

         [[nodiscard]] auto retain_transaction() const -> std::shared_ptr< pq::transaction >;
         void check_current_transaction() const;
         [[nodiscard]] auto operation_deadline() const -> internal::deadline;
         [[nodiscard]] auto in_pipeline() const noexcept -> bool;
         [[nodiscard]] auto get_execute_result( internal::deadline end ) -> result;

         // The caller has checked transaction order and protocol access before binding.
         template< typename... As >
         void send_impl( const internal::deadline* end, internal::statement statement, As&&... as )
         {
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
            query_state::send_indexed( statement, typename gen::outer_sequence(), typename gen::inner_sequence(), std::tie( ts... ) );
         }

         void bind_and_send( const internal::statement statement )
         {
            send_params( statement, 0, nullptr, nullptr, nullptr, nullptr );
         }

         template< typename... As >
            requires internal::direct_parameters< As... > && internal::valid_parameter_count< As... >
         void bind_and_send( const internal::statement statement, As&&... as )
         {
            // Keep conversion temporaries alive until libpq has read the parameter values.
            send_traits( statement, internal::direct_parameter_traits< As >( std::forward< As >( as ) )... );
         }

         template< typename Allocator >
         void send_arrays( const internal::statement statement, const internal::basic_parameter_storage< Allocator >& arrays )
         {
            send_params( statement, static_cast< int >( arrays.size() ), arrays.types.data(), arrays.values.data(), arrays.lengths.data(), arrays.formats.data() );
         }

         template< typename... As >
            requires internal::has_dynamic_parameter< As... >
         void bind_and_send( const internal::statement statement, As&&... as )
         {
            // Check the whole pack before converting or moving any argument.
            std::size_t remaining = PQ_QUERY_PARAM_MAX_LIMIT;
            ( internal::count_parameter( as, remaining ), ... );
            const auto columns = PQ_QUERY_PARAM_MAX_LIMIT - remaining;
            if( columns == 0 ) {
               bind_and_send( statement );
               return;
            }

            constexpr auto bindings = ( std::size_t{ 0 } + ... + !parameter_type_dynamic< As > );
            internal::submission_buffer buffer( columns, bindings );
            auto& storage = buffer.storage;
            const auto append = [ & ]< typename A >( A&& a ) {
               if constexpr( parameter_type_dynamic< A > ) {
                  // Input lists keep their values alive until submission returns.
                  if( a.m_storage ) {
                     storage.append_columns( *a.m_storage );
                  }
               }
               else {
                  storage.append( std::forward< A >( a ) );
               }
            };
            ( append( std::forward< As >( as ) ), ... );
            send_arrays( statement, storage );
         }

         template< parameter_type_dynamic A >
         void bind_and_send( const internal::statement statement, A&& p )
         {
            if( const auto& storage = p.m_storage ) {
               send_arrays( statement, *storage );
            }
            else {
               bind_and_send( statement );
            }
         }

         [[nodiscard]] auto connection() const noexcept -> std::shared_ptr< pq::connection >
         {
            return m_connection;
         }

         template< statement_type S, typename... As >
            requires internal::statement_parameters< As... >
         void send( S&& statement, As&&... as )
         {
            const internal::checked_statement checked( statement );
            check_current_transaction();
            send_impl( nullptr, checked.get(), std::forward< As >( as )... );
            m_pending_result = !in_pipeline();
         }

         void set_single_row_mode();
         [[nodiscard]] static auto checked_rows_per_chunk( stream_options options ) -> int;
         void set_chunk_mode( stream_options options );
         void set_chunk_mode_impl( int rows );

         [[nodiscard]] auto try_get_result() -> std::optional< result >;
         [[nodiscard]] auto get_result() -> result;
         void consume_pipeline_sync();
      };

   }  // namespace internal

}  // namespace tao::pq

#endif
