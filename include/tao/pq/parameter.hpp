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

#include <libpq-fe.h>

#include <tao/pq/binary.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/parameter_traits.hpp>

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

      template< typename... As >
      inline constexpr std::size_t parameter_size = ( parameter_size< std::decay_t< As > > + ... + 0 );

      template< typename A >
      inline constexpr std::size_t parameter_size< A > = parameter_traits< A >::columns;

      template< std::size_t Max >
      inline constexpr std::size_t parameter_size< parameter< Max > > = Max;

      // Subtract each fixed width to avoid overflow. Dynamic lists are checked at binding time.
      template< typename... As >
      inline constexpr bool valid_parameter_count = [] {
         constexpr std::array< std::size_t, sizeof...( As ) > widths = { (is_parameter< std::decay_t< As > > ? 0 : parameter_size< std::decay_t< As > >)... };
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

   template< std::size_t Max >
   class parameter
   {
      static_assert( Max > 0 && Max <= PQ_QUERY_PARAM_MAX_LIMIT, "invalid PostgreSQL parameter capacity" );

   private:
      std::size_t m_pos = 0;
      // One owner per binding, which may supply several libpq columns.
      std::shared_ptr< const void > m_params[ Max ];

      int m_size = 0;
      Oid m_types[ Max ];
      const char* m_values[ Max ];
      int m_lengths[ Max ];
      int m_formats[ Max ];

      template< std::size_t >
      friend class parameter;

      friend class transaction_base;

      template< std::size_t... Is >
      void fill( const auto& t, std::index_sequence< Is... > /*unused*/ )
      {
         ( ( m_types[ m_size + Is ] = std::to_underlying( t.template type< Is >() ) ), ... );
         ( ( m_values[ m_size + Is ] = t.template value< Is >() ), ... );
         ( ( m_lengths[ m_size + Is ] = t.template length< Is >() ), ... );
         ( ( m_formats[ m_size + Is ] = t.template format< Is >() ), ... );
         internal::validate_parameter_lengths( sizeof...( Is ), m_values + m_size, m_lengths + m_size, m_formats + m_size );
      }

      template< std::size_t Columns >
      void capture_values()
      {
         auto storage = std::make_shared< std::array< std::string, Columns > >();
         for( std::size_t i = 0; i < Columns; ++i ) {
            const auto column = static_cast< std::size_t >( m_size ) + i;
            auto& value = m_values[ column ];
            if( value == nullptr ) {
               continue;
            }

            // Text is zero-terminated. Binary values may contain zeros or lack a terminator.
            auto& bytes = ( *storage )[ i ];
            if( m_formats[ column ] == 0 ) {
               bytes.assign( value );
            }
            else {
               bytes.assign( value, static_cast< std::size_t >( m_lengths[ column ] ) );
            }
            value = bytes.c_str();
         }
         m_params[ m_pos++ ] = std::move( storage );
      }

      template< parameter_type_direct A >
      void bind_impl( A&& a )
      {
         using D = std::decay_t< A&& >;

         constexpr auto columns = parameter_traits< D >::columns;
         static_assert( columns > 0 );

         using traits_t = parameter_traits< D >;
         constexpr auto indices = std::make_index_sequence< columns >();
         if constexpr( traits_t::self_contained ) {
            auto traits = std::make_shared< traits_t >( std::as_const( a ) );
            fill( *traits, indices );
            m_params[ m_pos++ ] = std::move( traits );
         }
         else if constexpr( std::same_as< A, std::string > || std::same_as< A, binary > ) {
            auto storage = std::make_shared< D >( std::forward< A >( a ) );
            fill( traits_t( *storage ), indices );
            m_params[ m_pos++ ] = std::move( storage );
         }
         else {
            // Adding const to a mutable character buffer changes its termination rules.
            using input_t = std::remove_reference_t< A >;
            std::conditional_t< std::same_as< D, char* >, input_t, const input_t >& input = a;
            const traits_t traits( input );
            fill( traits, indices );
            capture_values< columns >();
         }
         m_size += columns;
      }

      template< parameter_type_dynamic P >
      void append_unchecked( P&& p ) noexcept
      {
         // Copy only initialized metadata. The owners keep the bound values alive.
         for( int n = 0; n < p.m_size; ++n ) {
            m_types[ m_size + n ] = p.m_types[ n ];
            m_values[ m_size + n ] = p.m_values[ n ];
            m_lengths[ m_size + n ] = p.m_lengths[ n ];
            m_formats[ m_size + n ] = p.m_formats[ n ];
         }
         for( std::size_t i = 0; i < p.m_pos; ++i ) {
            m_params[ m_pos + i ] = std::forward< P >( p ).m_params[ i ];
         }
         m_pos += p.m_pos;
         m_size += p.m_size;
         if constexpr( std::is_rvalue_reference_v< P&& > ) {
            p.m_pos = 0;
            p.m_size = 0;
         }
      }

      template< std::size_t N >
      void bind_impl( const parameter< N >& p ) noexcept
      {
         append_unchecked( p );
      }

      template< parameter_type A >
      [[nodiscard]] static auto bound_size( A& a ) noexcept -> std::size_t
      {
         if constexpr( parameter_type_dynamic< A > ) {
            return a.size();
         }
         else {
            return parameter_traits< std::decay_t< A > >::columns;
         }
      }

      template< parameter_type... As >
      void bind_all( const std::size_t remaining, As&&... as )
      {
         if( ( bound_size( as ) + ... + std::size_t( 0 ) ) > remaining ) {
            throw std::length_error( "too many parameters!" );
         }
         ( bind_impl( std::forward< As >( as ) ), ... );
      }

   public:
      template< parameter_type... As >
         requires( sizeof...( As ) != 1 || !( parameter_type_dynamic< As > && ... ) )
      explicit parameter( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         bind_all( Max, std::forward< As >( as )... );
      }

      parameter( const parameter& p ) noexcept
      {
         append_unchecked( p );
      }

      parameter( parameter&& p ) noexcept
      {
         append_unchecked( std::move( p ) );
      }

      template< std::size_t N >
      explicit parameter( const parameter< N >& p )
      {
         bind_all( Max, p );
      }

      template< std::size_t N >
      explicit parameter( parameter< N >&& p )
      {
         if( static_cast< std::size_t >( p.m_size ) > Max ) {
            throw std::length_error( "too many parameters!" );
         }
         append_unchecked( std::move( p ) );
      }

      auto operator=( const parameter& p ) noexcept -> parameter&
      {
         if( this != &p ) {
            reset();
            append_unchecked( p );
         }
         return *this;
      }

      auto operator=( parameter&& p ) noexcept -> parameter&
      {
         if( this != &p ) {
            reset();
            append_unchecked( std::move( p ) );
         }
         return *this;
      }

      template< std::size_t N >
      auto operator=( const parameter< N >& p ) -> parameter&
      {
         return *this = parameter( p );
      }

      template< std::size_t N >
      auto operator=( parameter< N >&& p ) -> parameter&
      {
         return *this = parameter( std::move( p ) );
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         return static_cast< std::size_t >( m_size );
      }

      [[nodiscard]] static constexpr auto capacity() noexcept -> std::size_t
      {
         return Max;
      }

      [[nodiscard]] auto empty() const noexcept -> bool
      {
         return m_size == 0;
      }

      template< parameter_type... As >
      void bind( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         if constexpr( sizeof...( As ) <= 1 ) {
            bind_all( Max - size(), std::forward< As >( as )... );
         }
         else {
            // Keep the original list intact until all conversions succeed, even
            // when it appears more than once among the arguments.
            parameter pending;
            pending.bind_all( Max - size(), std::forward< As >( as )... );
            append_unchecked( std::move( pending ) );
         }
      }

      template< parameter_type... As >
      void reset( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         if constexpr( sizeof...( As ) == 0 ) {
            for( std::size_t i = 0; i != m_pos; ++i ) {
               m_params[ i ].reset();
            }
            m_pos = 0;
            m_size = 0;
         }
         else {
            parameter replacement;
            replacement.bind_all( Max, std::forward< As >( as )... );
            *this = std::move( replacement );
         }
      }
   };

}  // namespace tao::pq

#endif
