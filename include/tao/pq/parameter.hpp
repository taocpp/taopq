// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_HPP
#define TAO_PQ_PARAMETER_HPP

#include <array>
#include <concepts>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/placeholder.hpp>

namespace tao::pq
{
   class transaction;

   template< std::size_t Max = 16 >
   class parameter;

   namespace internal
   {
      template< typename >
      inline constexpr bool is_parameter = false;

      template< std::size_t Max >
      inline constexpr bool is_parameter< parameter< Max > > = true;

      template< typename A >
      inline constexpr std::size_t fixed_parameter_size = parameter_traits< A >::columns;

      template< std::size_t Max >
      inline constexpr std::size_t fixed_parameter_size< parameter< Max > > = 0;

      // Subtract each fixed width to avoid overflow. Dynamic lists are checked at binding time.
      template< typename... As >
      inline constexpr bool valid_parameter_count = [] {
         constexpr std::array< std::size_t, sizeof...( As ) > widths = { fixed_parameter_size< std::decay_t< As > >... };
         std::size_t remaining = PQ_QUERY_PARAM_MAX_LIMIT;
         for( const auto width : widths ) {
            if( width > remaining ) {
               return false;
            }
            remaining -= width;
         }
         return true;
      }();

   }  // namespace internal

   template< typename T >
   concept parameter_type_dynamic = internal::is_parameter< std::decay_t< T > >;

   template< typename T >
   concept parameter_type = parameter_type_direct< T > || parameter_type_dynamic< T >;

   namespace internal
   {
      // Only a private, unpublished storage object is ever modified.
      struct parameter_storage
      {
         // One owner per binding, which may supply several libpq columns.
         std::vector< std::shared_ptr< const void > > owners;
         std::vector< Oid > types;
         std::vector< const char* > values;
         std::vector< int > lengths;
         std::vector< int > formats;

         explicit parameter_storage( const std::size_t columns )
         {
            owners.reserve( columns );
            types.reserve( columns );
            values.reserve( columns );
            lengths.reserve( columns );
            formats.reserve( columns );
         }

         [[nodiscard]] auto size() const noexcept -> std::size_t
         {
            return values.size();
         }

         void append( const std::shared_ptr< const parameter_storage >& source )
         {
            if( source ) {
               owners.insert( owners.end(), source->owners.begin(), source->owners.end() );
               types.insert( types.end(), source->types.begin(), source->types.end() );
               values.insert( values.end(), source->values.begin(), source->values.end() );
               lengths.insert( lengths.end(), source->lengths.begin(), source->lengths.end() );
               formats.insert( formats.end(), source->formats.begin(), source->formats.end() );
            }
         }

         template< std::size_t... Is >
         void fill( const auto& t, std::index_sequence< Is... > /*unused*/ )
         {
            const auto offset = size();
            ( types.push_back( std::to_underlying( t.template type< Is >() ) ), ... );
            ( values.push_back( t.template value< Is >() ), ... );
            ( lengths.push_back( t.template length< Is >() ), ... );
            ( formats.push_back( t.template format< Is >() ), ... );
            internal::validate_parameter_lengths( sizeof...( Is ), values.data() + offset, lengths.data() + offset, formats.data() + offset );
         }

         template< std::size_t Columns >
         void capture_values()
         {
            auto storage = std::make_shared< std::array< std::string, Columns > >();
            for( std::size_t i = 0; i < Columns; ++i ) {
               const auto column = size() - Columns + i;
               auto& value = values[ column ];
               if( value == nullptr ) {
                  continue;
               }

               // Text is zero-terminated. Binary values may contain zeros or lack a terminator.
               auto& bytes = ( *storage )[ i ];
               if( formats[ column ] == 0 ) {
                  bytes.assign( value );
               }
               else {
                  bytes.assign( value, static_cast< std::size_t >( lengths[ column ] ) );
               }
               value = bytes.c_str();
            }
            owners.push_back( std::move( storage ) );
         }

         template< parameter_type_direct A >
         void append( A&& a )
         {
            using D = std::decay_t< A&& >;

            constexpr auto columns = parameter_traits< D >::columns;

            using traits_t = parameter_traits< D >;
            constexpr auto indices = std::make_index_sequence< columns >();
            if constexpr( traits_t::self_contained ) {
               auto traits = std::make_shared< traits_t >( std::as_const( a ) );
               fill( *traits, indices );
               owners.push_back( std::move( traits ) );
            }
            else if constexpr( std::same_as< A, std::string > ) {
               auto storage = std::make_shared< D >( std::forward< A >( a ) );
               fill( traits_t( *storage ), indices );
               owners.push_back( std::move( storage ) );
            }
            else {
               // Adding const to a mutable character buffer changes its termination rules.
               using input_t = std::remove_reference_t< A >;
               std::conditional_t< std::same_as< D, char* >, input_t, const input_t >& input = a;
               const traits_t traits( input );
               fill( traits, indices );
               capture_values< columns >();
            }
         }
      };

   }  // namespace internal

   template< std::size_t Max >
   class parameter
   {
      static_assert( Max > 0 && Max <= PQ_QUERY_PARAM_MAX_LIMIT, "invalid PostgreSQL parameter capacity" );

   private:
      template< std::size_t >
      friend class parameter;

      friend class transaction_base;

      using snapshot = std::shared_ptr< const internal::parameter_storage >;
      snapshot m_storage;
      bool m_busy = false;

      static constexpr const char* recursive_mutation = "recursive parameter mutation";

      static void check_size( const std::size_t width, const std::size_t remaining )
      {
         if( width > remaining ) {
            throw std::length_error( "too many parameters!" );
         }
      }

      template< parameter_type A >
      [[nodiscard]] static auto capture( A&& a ) noexcept -> decltype( auto )
      {
         if constexpr( parameter_type_dynamic< A > ) {
            return snapshot( a.m_storage );
         }
         else {
            return std::forward< A >( a );
         }
      }

      [[nodiscard]] static auto width( const snapshot& p ) noexcept -> std::size_t
      {
         return p ? p->size() : 0;
      }

      template< parameter_type_direct A >
      [[nodiscard]] static constexpr auto width( A&& ) noexcept -> std::size_t
      {
         return parameter_traits< std::decay_t< A > >::columns;
      }

      template< typename... As >
      [[nodiscard]] static auto build( const snapshot& initial, As&&... as ) -> snapshot
      {
         const auto available = Max - width( initial );
         auto remaining = available;
         const auto count = [ & ]( const std::size_t n ) {
            check_size( n, remaining );
            remaining -= n;
         };
         ( count( width( as ) ), ... );
         if( remaining == available ) {
            return initial;
         }
         auto pending = std::make_shared< internal::parameter_storage >( Max - remaining );
         pending->append( initial );
         ( pending->append( std::forward< As >( as ) ), ... );
         return pending;
      }

      template< bool WithPlaceholders, parameter_type... As >
      auto append( As&&... as ) noexcept( sizeof...( As ) == 0 ) -> std::string
      {
         if constexpr( sizeof...( As ) == 0 ) {
            return {};
         }
         else {
            const internal::recursion_guard guard( m_busy, recursive_mutation );
            // Snapshot every list before a conversion can change a later argument.
            auto pending = build( m_storage, capture( std::forward< As >( as ) )... );
            if( pending == m_storage ) {
               return {};
            }
            // Formatting can throw. Publish the new bindings only once the SQL is ready.
            std::string sql;
            if constexpr( WithPlaceholders ) {
               const auto previous = size();
               sql = pq::placeholders( width( pending ) - previous, previous + 1 );
            }
            m_storage = std::move( pending );
            return sql;
         }
      }

      template< std::size_t N >
      void move_from( parameter< N >& source )
      {
         const internal::recursion_guard destination_guard( m_busy, recursive_mutation );
         const internal::recursion_guard source_guard( source.m_busy, recursive_mutation );
         check_size( source.size(), Max );
         m_storage = std::move( source.m_storage );
      }

   public:
      explicit parameter() noexcept = default;

      template< parameter_type... As >
         requires( sizeof...( As ) > 0 && ( sizeof...( As ) != 1 || !( parameter_type_dynamic< As > && ... ) ) )
      explicit parameter( As&&... as )
      {
         reset( std::forward< As >( as )... );
      }

      parameter( const parameter& p ) noexcept
         : m_storage( p.m_storage )
      {}

      parameter( parameter&& p ) noexcept( false )
      {
         move_from( p );
      }

      template< std::size_t N >
      explicit parameter( const parameter< N >& p )
      {
         check_size( p.size(), Max );
         m_storage = p.m_storage;
      }

      template< std::size_t N >
      explicit parameter( parameter< N >&& p )
      {
         move_from( p );
      }

      ~parameter()
      {
         m_busy = true;
         m_storage.reset();
      }

      auto operator=( const parameter& p ) -> parameter&
      {
         if( this != &p ) {
            const internal::recursion_guard guard( m_busy, recursive_mutation );
            m_storage = p.m_storage;
         }
         return *this;
      }

      auto operator=( parameter&& p ) noexcept( false ) -> parameter&
      {
         if( this != &p ) {
            move_from( p );
         }
         return *this;
      }

      template< std::size_t N >
      auto operator=( const parameter< N >& p ) -> parameter&
      {
         const internal::recursion_guard guard( m_busy, recursive_mutation );
         check_size( p.size(), Max );
         m_storage = p.m_storage;
         return *this;
      }

      template< std::size_t N >
      auto operator=( parameter< N >&& p ) -> parameter&
      {
         move_from( p );
         return *this;
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         return width( m_storage );
      }

      [[nodiscard]] static constexpr auto capacity() noexcept -> std::size_t
      {
         return Max;
      }

      [[nodiscard]] auto empty() const noexcept -> bool
      {
         return !m_storage;
      }

      template< parameter_type... As >
      void bind( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         (void)append< false >( std::forward< As >( as )... );
      }

      [[nodiscard]] auto placeholders() const -> std::string
      {
         return pq::placeholders( size() );
      }

      template< parameter_type_direct A >
         requires( parameter_traits< std::decay_t< A > >::columns == 1 )
      [[nodiscard]] auto bind_placeholder( A&& a ) -> std::string
      {
         return bind_placeholders( std::forward< A >( a ) );
      }

      template< parameter_type... As >
      [[nodiscard]] auto bind_placeholders( As&&... as ) noexcept( sizeof...( As ) == 0 ) -> std::string
      {
         return append< true >( std::forward< As >( as )... );
      }

      template< parameter_type... As >
      void reset( As&&... as )
      {
         const internal::recursion_guard guard( m_busy, recursive_mutation );
         if constexpr( sizeof...( As ) == 0 ) {
            m_storage.reset();
         }
         else {
            m_storage = build( {}, capture( std::forward< As >( as ) )... );
         }
      }
   };

}  // namespace tao::pq

#endif
