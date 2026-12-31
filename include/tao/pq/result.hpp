// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_HPP
#define TAO_PQ_RESULT_HPP

#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/view_iterator.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/result_status.hpp>
#include <tao/pq/result_traits.hpp>
#include <tao/pq/result_traits_optional.hpp>
#include <tao/pq/result_traits_pair.hpp>
#include <tao/pq/result_traits_tuple.hpp>
#include <tao/pq/row.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   class connection;
   class table_reader;
   class table_writer;

   namespace internal
   {
      class query_state;
   }

   class result final
   {
   private:
      friend class connection;
      friend class describe_attempt;
      friend class query_attempt;
      friend class row;
      friend class table_reader;
      friend class table_writer;
      friend class internal::query_state;

      std::shared_ptr< PGresult > m_pgresult;
      std::size_t m_columns;
      std::size_t m_rows;

      void check_row( const std::size_t row ) const;
      void check_column( std::size_t column ) const;
      [[nodiscard]] auto index_impl( const char* in_name ) const -> std::size_t;

      template< typename T, typename R >
      [[nodiscard]] static auto iter_impl( R&& rows )
      {
         internal::check_columns< T >( rows.m_columns, "result" );
         // Deducing the lambda's return type would strip references and top-level cv-qualifiers.
         return std::views::transform( std::forward< R >( rows ), []( const row& r ) -> T { return r.get< T >( 0 ); } );
      }

      // Consumes a nonempty native result after protocol accounting is complete.
      explicit result( internal::native_result pgresult );

   public:
      result( const result& ) noexcept = default;

      // Moves share the native result so the source and its views remain usable.
      result( result&& other ) noexcept
         : result( other )  // NOLINT(performance-move-constructor-init)
      {}

      auto operator=( const result& ) & noexcept -> result& = default;

      auto operator=( result&& other ) & noexcept -> result&
      {
         return *this = other;
      }

      ~result() = default;

      [[nodiscard]] auto status() const noexcept -> result_status;
      [[nodiscard]] auto command_tag() const -> std::string;
      [[nodiscard]] auto has_rows_affected() const noexcept -> bool;
      [[nodiscard]] auto rows_affected() const -> std::size_t;

      void expect_rows( std::size_t expected ) const;
      void expect_columns( std::size_t expected ) const;
      void expect_rows_affected( std::size_t expected ) const;

      [[nodiscard]] auto parameters() const noexcept -> std::size_t;
      [[nodiscard]] auto parameter_type( std::size_t parameter ) const -> oid;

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
      [[nodiscard]] auto index( T&& in_name ) const -> std::size_t
      {
         return index_impl( internal::checked_text( in_name ).c_str() );
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         return m_rows;
      }

      [[nodiscard]] auto empty() const noexcept -> bool
      {
         return size() == 0;
      }

      using value_type = row;
      using size_type = std::size_t;
      using difference_type = std::ptrdiff_t;

      using reference = value_type;
      using const_reference = value_type;

      using const_iterator = internal::view_iterator< result, value_type, const result* >;
      using iterator = const_iterator;
      using const_reverse_iterator = internal::reverse_view_iterator< result, value_type, const result* >;
      using reverse_iterator = const_reverse_iterator;

      [[nodiscard]] auto begin() const& noexcept -> const_iterator
      {
         return { this, 0 };
      }

      [[nodiscard]] auto end() const& noexcept -> const_iterator
      {
         return { this, static_cast< difference_type >( size() ) };
      }

      [[nodiscard]] auto cbegin() const& noexcept
      {
         return begin();
      }

      [[nodiscard]] auto cend() const& noexcept
      {
         return end();
      }

      [[nodiscard]] auto rbegin() const& noexcept -> const_reverse_iterator
      {
         return const_reverse_iterator( end() );
      }

      [[nodiscard]] auto rend() const& noexcept -> const_reverse_iterator
      {
         return const_reverse_iterator( begin() );
      }

      [[nodiscard]] auto crbegin() const& noexcept
      {
         return rbegin();
      }

      [[nodiscard]] auto crend() const& noexcept
      {
         return rend();
      }

      // Iterators and rows refer to this result object.
      auto begin() const&& -> const_iterator = delete;
      auto end() const&& -> const_iterator = delete;
      auto cbegin() const&& -> const_iterator = delete;
      auto cend() const&& -> const_iterator = delete;
      auto rbegin() const&& -> const_reverse_iterator = delete;
      auto rend() const&& -> const_reverse_iterator = delete;
      auto crbegin() const&& -> const_reverse_iterator = delete;
      auto crend() const&& -> const_reverse_iterator = delete;

      template< result_type T >
      [[nodiscard]] auto iter() const&
      {
         return iter_impl< T >( *this );
      }

      template< result_type T >
      [[nodiscard]] auto iter() &&
      {
         return iter_impl< T >( std::move( *this ) );
      }

      template< internal::result_element T, internal::result_element U, internal::result_element... Ts >
         requires result_type< std::tuple< T, U, Ts... > >
      [[nodiscard]] auto iter() const&
      {
         return iter< std::tuple< T, U, Ts... > >();
      }

      template< internal::result_element T, internal::result_element U, internal::result_element... Ts >
         requires result_type< std::tuple< T, U, Ts... > >
      [[nodiscard]] auto iter() &&
      {
         return std::move( *this ).iter< std::tuple< T, U, Ts... > >();
      }

      template< typename T, typename... Ts >
      auto iter() const&& = delete;

      [[nodiscard]] auto is_null( const std::size_t row, const std::size_t column ) const -> bool;
      [[nodiscard]] auto get( const std::size_t row, const std::size_t column ) const& -> const char*;

      [[nodiscard]] auto operator[]( const std::size_t row ) const& noexcept
      {
         return pq::row( *this, row, 0, m_columns );
      }

      [[nodiscard]] auto at( const std::size_t row ) const& -> pq::row;

      auto get( std::size_t, std::size_t ) const&& -> const char* = delete;

      template< result_type T >
      [[nodiscard]] auto as() const& -> T
      {
         switch( size() ) {
            case 0:
               throw result_error( "invalid empty result, expected 1 row" );

            case 1:
               return ( *this )[ 0 ].as< T >();

            default:
               throw result_error( std::format( "invalid result size: {} rows, expected 1 row", m_rows ) );
         }
      }

      template< result_type T >
         requires( !self_contained_result_type< T > )
      auto as() const&& = delete;

      template< internal::optional_result T >
      [[nodiscard]] auto optional() const& -> std::optional< T >
      {
         switch( size() ) {
            case 0:
               // Even an empty result must match the column count expected by T.
               internal::check_columns< T >( m_columns, "result" );
               return std::nullopt;

            case 1:
               return std::optional< T >( std::in_place, ( *this )[ 0 ].as< T >() );

            default:
               throw result_error( std::format( "invalid result size: {} rows, expected 0 or 1 rows", m_rows ) );
         }
      }

      template< result_type T >
         requires( !self_contained_result_type< T > )
      auto optional() const&& = delete;

      template< internal::result_element T, internal::result_element U >
         requires result_type< std::pair< T, U > >
      [[nodiscard]] auto pair() const&
      {
         return as< std::pair< T, U > >();
      }

      template< internal::result_element T, internal::result_element U >
         requires( !self_contained_result_type< std::pair< T, U > > )
      auto pair() const&& = delete;

      template< internal::result_element... Ts >
         requires result_type< std::tuple< Ts... > >
      [[nodiscard]] auto tuple() const&
      {
         return as< std::tuple< Ts... > >();
      }

      template< internal::result_element... Ts >
         requires( !self_contained_result_type< std::tuple< Ts... > > )
      auto tuple() const&& = delete;

      template< typename T >
         requires internal::result_container< T, row >
      [[nodiscard]] auto as_container() const& -> T
      {
         internal::check_columns< typename T::value_type >( m_columns, "result" );
         T nrv;
         if constexpr( requires { nrv.reserve( size() ); } ) {
            nrv.reserve( size() );
         }
         for( const auto row : *this ) {
            internal::collect_row( nrv, row );
         }
         return nrv;
      }

      template< typename T >
         requires( !self_contained_result_type< typename T::value_type > )
      auto as_container() const&& = delete;

      template< internal::vector_element T, typename... Ts >
         requires internal::result_container< std::vector< T, Ts... >, row >
      [[nodiscard]] auto vector() const& -> std::vector< T, Ts... >
      {
         return as_container< std::vector< T, Ts... > >();
      }

      template< internal::vector_element T, typename... Ts >
         requires( !self_contained_result_type< T > )
      auto vector() const&& = delete;

      template< internal::container_object K, internal::mapped_element V, typename... Ts >
         requires internal::result_container< std::map< K, V, Ts... >, row >
      [[nodiscard]] auto map() const& -> std::map< K, V, Ts... >
      {
         return as_container< std::map< K, V, Ts... > >();
      }

      template< internal::container_object K, internal::mapped_element V, typename... Ts >
         requires( !self_contained_result_type< typename std::map< K, V, Ts... >::value_type > )
      auto map() const&& = delete;

      [[nodiscard]] auto underlying_raw_ptr() & noexcept -> PGresult*
      {
         return m_pgresult.get();
      }

      [[nodiscard]] auto underlying_raw_ptr() const& noexcept -> const PGresult*
      {
         return m_pgresult.get();
      }

      auto underlying_raw_ptr() const&& -> const PGresult* = delete;
   };

}  // namespace tao::pq

#endif
