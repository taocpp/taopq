// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_HPP
#define TAO_PQ_RESULT_HPP

#include <concepts>
#include <cstddef>
#include <format>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/check_columns.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/view_iterator.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/result_status.hpp>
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
   class transaction_base;

   class result final
   {
   private:
      friend class connection;
      friend class describe_attempt;
      friend class row;
      friend class table_reader;
      friend class table_writer;
      friend class transaction_base;

      std::shared_ptr< PGresult > m_pgresult;
      std::size_t m_columns;
      std::size_t m_rows;

      void check_row( const std::size_t row ) const;
      void check_column( std::size_t column ) const;
      [[nodiscard]] auto field_size( std::size_t row, std::size_t column ) const -> std::size_t;
      [[nodiscard]] auto index_impl( const char* in_name ) const -> std::size_t;
      [[nodiscard]] auto get_nullable( std::size_t row, std::size_t column ) const -> const char*;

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

      template< result_type T, result_type... Ts >
         requires( sizeof...( Ts ) == 0 || result_type< std::tuple< T, Ts... > > )
      [[nodiscard]] auto iter() const&
      {
         if constexpr( sizeof...( Ts ) == 0 ) {
            internal::check_columns< T >( m_columns, "result" );
            return std::views::transform( *this, []( const row& r ) { return r.as< T >(); } );
         }
         else {
            return iter< std::tuple< T, Ts... > >();
         }
      }

      template< result_type T, result_type... Ts >
      auto iter() const&& = delete;

      [[nodiscard]] auto is_null( const std::size_t row, const std::size_t column ) const -> bool;
      [[nodiscard]] auto get( const std::size_t row, const std::size_t column ) const& -> const char*;

      [[nodiscard]] auto operator[]( const std::size_t row ) const& noexcept
      {
         return pq::row( *this, row, 0, m_columns );
      }

      [[nodiscard]] auto at( const std::size_t row ) const& -> pq::row;

      auto get( std::size_t, std::size_t ) const&& -> const char* = delete;
      auto operator[]( std::size_t ) const&& -> pq::row = delete;
      auto at( std::size_t ) const&& -> pq::row = delete;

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
         requires( !result_traits_self_contained< T > )
      auto as() const&& = delete;

      template< result_type T >
         requires std::convertible_to< T, std::optional< T > >
      [[nodiscard]] auto optional() const& -> std::optional< T >
      {
         switch( size() ) {
            case 0:
               internal::check_columns< T >( m_columns, "result" );
               return std::nullopt;

            case 1:
               return ( *this )[ 0 ].as< T >();

            default:
               throw result_error( std::format( "invalid result size: {} rows, expected 0 or 1 rows", m_rows ) );
         }
      }

      template< result_type T >
         requires( !result_traits_self_contained< T > )
      auto optional() const&& = delete;

      template< result_type T, result_type U >
         requires result_type< std::pair< T, U > >
      [[nodiscard]] auto pair() const&
      {
         return as< std::pair< T, U > >();
      }

      template< result_type T, result_type U >
         requires( !result_traits_self_contained< std::pair< T, U > > )
      auto pair() const&& = delete;

      template< result_type... Ts >
         requires result_type< std::tuple< Ts... > >
      [[nodiscard]] auto tuple() const&
      {
         return as< std::tuple< Ts... > >();
      }

      template< result_type... Ts >
         requires( !result_traits_self_contained< std::tuple< Ts... > > )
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
         for( const auto& row : *this ) {
            nrv.insert( nrv.end(), row.as< typename T::value_type >() );
         }
         return nrv;
      }

      template< typename T >
         requires( !result_traits_self_contained< typename T::value_type > )
      auto as_container() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::vector< Ts... >, row >
      [[nodiscard]] auto vector() const&
      {
         return as_container< std::vector< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::vector< Ts... >::value_type > )
      auto vector() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::list< Ts... >, row >
      [[nodiscard]] auto list() const&
      {
         return as_container< std::list< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::list< Ts... >::value_type > )
      auto list() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::set< Ts... >, row >
      [[nodiscard]] auto set() const&
      {
         return as_container< std::set< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::set< Ts... >::value_type > )
      auto set() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::multiset< Ts... >, row >
      [[nodiscard]] auto multiset() const&
      {
         return as_container< std::multiset< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::multiset< Ts... >::value_type > )
      auto multiset() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::unordered_set< Ts... >, row >
      [[nodiscard]] auto unordered_set() const&
      {
         return as_container< std::unordered_set< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::unordered_set< Ts... >::value_type > )
      auto unordered_set() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::unordered_multiset< Ts... >, row >
      [[nodiscard]] auto unordered_multiset() const&
      {
         return as_container< std::unordered_multiset< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::unordered_multiset< Ts... >::value_type > )
      auto unordered_multiset() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::map< Ts... >, row >
      [[nodiscard]] auto map() const&
      {
         return as_container< std::map< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::map< Ts... >::value_type > )
      auto map() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::multimap< Ts... >, row >
      [[nodiscard]] auto multimap() const&
      {
         return as_container< std::multimap< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::multimap< Ts... >::value_type > )
      auto multimap() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::unordered_map< Ts... >, row >
      [[nodiscard]] auto unordered_map() const&
      {
         return as_container< std::unordered_map< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::unordered_map< Ts... >::value_type > )
      auto unordered_map() const&& = delete;

      template< typename... Ts >
         requires internal::result_container< std::unordered_multimap< Ts... >, row >
      [[nodiscard]] auto unordered_multimap() const&
      {
         return as_container< std::unordered_multimap< Ts... > >();
      }

      template< typename... Ts >
         requires( !result_traits_self_contained< typename std::unordered_multimap< Ts... >::value_type > )
      auto unordered_multimap() const&& = delete;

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
