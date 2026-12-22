// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_HPP
#define TAO_PQ_PARAMETER_HPP

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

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

   }  // namespace internal

   template< typename T >
   concept parameter_type_dynamic = internal::is_parameter< std::decay_t< T > >;

   template< typename T >
   concept parameter_type = parameter_type_direct< T > || parameter_type_dynamic< T >;

   template< std::size_t Max >
   class parameter
   {
   private:
      template< typename T >
      struct binder
      {
         const parameter_traits< T > m_traits;

         explicit binder( const T& t ) noexcept( noexcept( parameter_traits< T >( t ) ) )
            : m_traits( t )
         {}
      };

      template< typename T >
      struct holder
      {
         const T m_value;
         const parameter_traits< T > m_traits;

         explicit holder( T&& t ) noexcept( noexcept( parameter_traits< T >( t ) ) && std::is_nothrow_move_constructible_v< T > )
            : m_value( std::move( t ) ),
              m_traits( m_value )
         {}
      };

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
      }

      template< parameter_type_direct A >
      void bind_impl( A&& a )
      {
         using D = std::decay_t< A&& >;

         constexpr auto columns = parameter_traits< D >::columns;
         static_assert( columns > 0 );
         if( ( static_cast< std::size_t >( m_size ) + columns ) > Max ) {
            throw std::length_error( "too many parameters!" );
         }

         constexpr auto hold = std::is_rvalue_reference_v< A&& > && !parameter_traits< D >::self_contained;
         using container_t = std::conditional_t< hold, holder< D >, binder< D > >;

         auto bptr = std::make_shared< container_t >( std::forward< A >( a ) );
         parameter::fill( bptr->m_traits, std::make_index_sequence< columns >() );

         m_params[ m_pos++ ] = std::move( bptr );
         m_size += columns;
      }

      template< parameter_type_dynamic P >
      void append_unchecked( P&& p ) noexcept
      {
         // Copy only initialized metadata. The pointers refer into stable binding storage
         // or to external data borrowed by the original traits.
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
      void bind_impl( const parameter< N >& p )
      {
         if( static_cast< std::size_t >( m_size ) + static_cast< std::size_t >( p.m_size ) > Max ) {
            throw std::length_error( "too many parameters!" );
         }
         append_unchecked( p );
      }

   public:
      template< parameter_type... As >
         requires( sizeof...( As ) != 1 || !( parameter_type_dynamic< As > && ... ) )
      explicit parameter( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         parameter::bind( std::forward< As >( as )... );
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
         bind_impl( p );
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

      template< parameter_type... As >
      void bind( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         ( parameter::bind_impl( std::forward< As >( as ) ), ... );
      }

      template< parameter_type... As >
      void reset( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         for( std::size_t i = 0; i != m_pos; ++i ) {
            m_params[ i ].reset();
         }
         m_pos = 0;
         m_size = 0;
         parameter::bind( std::forward< As >( as )... );
      }
   };

}  // namespace tao::pq

#endif
