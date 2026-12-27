// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_HPP
#define TAO_PQ_PARAMETER_HPP

#include <array>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/is_array.hpp>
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

      // Dynamic lists are checked at binding time.
      template< std::size_t Max >
      inline constexpr std::size_t fixed_parameter_size< parameter< Max > > = 0;

      template< typename... As >
      inline constexpr bool valid_parameter_count = fits_parameter_limit( { fixed_parameter_size< std::decay_t< As > >... } );

   }  // namespace internal

   template< typename T >
   concept parameter_type_dynamic = internal::is_parameter< std::remove_cvref_t< T > > && !std::is_volatile_v< std::remove_reference_t< T > >;

   template< typename T >
   concept parameter_type = parameter_type_direct< T > || parameter_type_dynamic< T >;

   namespace internal
   {
      // Binding reads a const lvalue, except that mutable text buffers must retain their termination rules.
      template< typename T >
      using binding_input = std::conditional_t< std::same_as< std::decay_t< T >, char* > || has_character_buffer< std::remove_reference_t< T > >, T&, const std::remove_reference_t< T >& >;

      template< typename T >
      concept bindable_direct = parameter_type_direct< binding_input< T > >;

      template< typename T >
      concept bindable = parameter_type_dynamic< T > || bindable_direct< T >;

      // Constraining a template parameter pack directly would introduce an implicit fold.
      template< typename... As >
      concept bindable_parameters = all_true( { bindable< As >... } );

      template< typename... As >
      concept has_dynamic_parameter = !all_true( { !parameter_type_dynamic< As >... } );

      // Preserve references and array bounds. A proxy such as vector<bool>::reference
      // can supply the declared value type when it has no direct binding.
      // clang-format off
      template< typename R >
      concept bindable_range = std::ranges::input_range< R > &&
                               !parameter_type_dynamic< std::ranges::range_reference_t< R > > &&
                               ( bindable_direct< std::ranges::range_reference_t< R > > ||
                                 ( !std::is_reference_v< std::ranges::range_reference_t< R > > &&
                                   std::convertible_to< std::ranges::range_reference_t< R >, std::ranges::range_value_t< R > > &&
                                   bindable_direct< std::ranges::range_value_t< R > > ) );
      // clang-format on

      // Mixing in a dynamic list routes the entire pack through parameter::bind().
      template< typename... As >
      concept statement_parameters = ( has_dynamic_parameter< As... > ? bindable_parameters< As... > : direct_parameters< As... > ) && valid_parameter_count< As... >;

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
            // List initialization preserves accessor order without hitting Clang's fold nesting limit.
            static_cast< void >( std::initializer_list< int >{ ( types.push_back( std::to_underlying( t.template type< Is >() ) ), 0 )... } );
            static_cast< void >( std::initializer_list< int >{ ( values.push_back( t.template value< Is >() ), 0 )... } );
            static_cast< void >( std::initializer_list< int >{ ( lengths.push_back( t.template length< Is >() ), 0 )... } );
            static_cast< void >( std::initializer_list< int >{ ( formats.push_back( t.template format< Is >() ), 0 )... } );
            internal::validate_parameter_lengths( sizeof...( Is ), values.data() + offset, lengths.data() + offset, formats.data() + offset );
         }

         template< std::size_t... Is >
         void capture_values( const auto& traits, std::index_sequence< Is... > indices )
         {
            fill( traits, indices );
            constexpr auto columns = sizeof...( Is );
            auto storage = std::make_shared< std::array< std::string, columns > >();
            for( std::size_t i = 0; i < columns; ++i ) {
               const auto column = size() - columns + i;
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

         template< internal::bindable_direct A >
         void append( A&& a )
         {
            using D = std::decay_t< A&& >;

            constexpr auto columns = parameter_traits< D >::columns;

            using traits_t = parameter_traits< D >;
            constexpr auto indices = std::make_index_sequence< columns >();
            binding_input< A > input = a;
            if constexpr( traits_t::self_contained ) {
               auto traits = std::make_shared< traits_t >( input );
               fill( *traits, indices );
               owners.push_back( std::move( traits ) );
            }
            else if constexpr( std::same_as< A, std::string > ) {
               auto storage = std::make_shared< D >( std::forward< A >( a ) );
               fill( traits_t( *storage ), indices );
               owners.push_back( std::move( storage ) );
            }
            else {
               // Keep implicit conversion temporaries alive until the borrowed bytes are copied.
               capture_values( traits_t( input ), indices );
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

      template< internal::bindable A >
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

      template< internal::bindable_direct A >
      [[nodiscard]] static constexpr auto width( A&& ) noexcept -> std::size_t
      {
         return parameter_traits< std::decay_t< A > >::columns;
      }

      template< typename... As >
      [[nodiscard]] static auto build( const snapshot& initial, As&&... as ) -> snapshot
      {
         const auto available = Max - width( initial );
         auto remaining = available;
         for( const auto n : std::initializer_list< std::size_t >{ width( as )... } ) {
            check_size( n, remaining );
            remaining -= n;
         }
         if( remaining == available ) {
            return initial;
         }
         auto pending = std::make_shared< internal::parameter_storage >( Max - remaining );
         pending->append( initial );
         static_cast< void >( std::initializer_list< int >{ ( pending->append( std::forward< As >( as ) ), 0 )... } );
         return pending;
      }

      template< bool with_placeholders, typename... As >
      auto append( As&&... as ) noexcept( sizeof...( As ) == 0 ) -> std::string
      {
         if constexpr( sizeof...( As ) == 0 ) {
            return {};
         }
         else {
            const internal::recursion_guard guard( m_busy, recursive_mutation );
            // Snapshot every list before a conversion can change a later argument.
            auto pending = build( m_storage, capture( std::forward< As >( as ) )... );
            // At PostgreSQL's parameter limit, even pq::placeholders( 0, size() + 1 ) would throw.
            if( pending == m_storage ) {
               return {};
            }
            // Formatting can throw. Publish the new bindings only once the SQL is ready.
            std::string sql;
            if constexpr( with_placeholders ) {
               const auto previous = size();
               sql = pq::placeholders( width( pending ) - previous, previous + 1 );
            }
            m_storage = std::move( pending );
            return sql;
         }
      }

      template< std::size_t N >
      void move_from( parameter< N >& source ) noexcept( N <= Max )
      {
         assert( !m_busy && !source.m_busy );
         if constexpr( N > Max ) {
            check_size( source.size(), Max );
         }
         m_storage = std::move( source.m_storage );
      }

   public:
      explicit parameter() noexcept = default;

      // A forwarding reference would beat the copy constructor for a mutable parameter list.
      template< typename... As >
         requires( sizeof...( As ) > 0 && ( sizeof...( As ) != 1 || !internal::has_dynamic_parameter< As... > ) && internal::bindable_parameters< As... > )
      explicit parameter( As&&... as )
      {
         reset( std::forward< As >( as )... );
      }

      parameter( const parameter& p ) noexcept
         : m_storage( p.m_storage )
      {}

      parameter( parameter&& p ) noexcept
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

      ~parameter() = default;

      auto operator=( const parameter& p ) noexcept -> parameter&
      {
         if( this != &p ) {
            assert( !m_busy );
            m_storage = p.m_storage;
         }
         return *this;
      }

      auto operator=( parameter&& p ) noexcept -> parameter&
      {
         if( this != &p ) {
            move_from( p );
         }
         return *this;
      }

      template< std::size_t N >
      auto operator=( const parameter< N >& p ) -> parameter&
      {
         assert( !m_busy );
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

      template< typename... As >
         requires internal::bindable_parameters< As... >
      void bind( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         (void)append< false >( std::forward< As >( as )... );
      }

      template< internal::bindable_range R >
      void bind_range( R&& range )
      {
         const internal::recursion_guard guard( m_busy, recursive_mutation );
         using reference = std::ranges::range_reference_t< R >;
         constexpr bool direct = internal::bindable_direct< reference >;
         using element = std::conditional_t< direct, reference, std::ranges::range_value_t< R > >;
         constexpr auto columns = parameter_traits< std::decay_t< element > >::columns;

         auto reserve = size();
         if constexpr( std::ranges::sized_range< R > ) {
            // Compare before narrowing or multiplying a potentially wider count.
            using count_type = std::common_type_t< std::ranges::range_size_t< R >, std::size_t >;
            const auto count = static_cast< count_type >( std::ranges::size( range ) );
            if( count > ( Max - size() ) / columns ) {
               throw std::length_error( "too many parameters!" );
            }
            reserve += static_cast< std::size_t >( count ) * columns;
         }

         auto it = std::ranges::begin( range );
         const auto end = std::ranges::end( range );
         if( it == end ) {
            return;
         }
         if constexpr( !std::ranges::sized_range< R > ) {
            check_size( columns, Max - size() );
            reserve += columns;
         }

         auto pending = std::make_shared< internal::parameter_storage >( reserve );
         pending->append( m_storage );
         do {
            check_size( columns, Max - pending->size() );
            if constexpr( direct ) {
               pending->append( *it );
            }
            else {
               pending->append( static_cast< element >( *it ) );
            }
         } while( ++it != end );
         m_storage = std::move( pending );
      }

      [[nodiscard]] auto placeholders() const -> std::string
      {
         return pq::placeholders( size() );
      }

      template< internal::bindable_direct A >
         requires( parameter_traits< std::decay_t< A > >::columns == 1 )
      [[nodiscard]] auto bind_placeholder( A&& a ) -> std::string
      {
         return bind_placeholders( std::forward< A >( a ) );
      }

      template< typename... As >
         requires internal::bindable_parameters< As... >
      [[nodiscard]] auto bind_placeholders( As&&... as ) noexcept( sizeof...( As ) == 0 ) -> std::string
      {
         return append< true >( std::forward< As >( as )... );
      }

      template< typename... As >
         requires internal::bindable_parameters< As... >
      void reset( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         if constexpr( sizeof...( As ) == 0 ) {
            assert( !m_busy );
            m_storage.reset();
         }
         else {
            const internal::recursion_guard guard( m_busy, recursive_mutation );
            if constexpr( sizeof...( As ) == 1 && internal::has_dynamic_parameter< As... > ) {
               // Even an rvalue list supplies its bindings without transferring ownership.
               auto source = capture( as... );
               check_size( width( source ), Max );
               m_storage = std::move( source );
            }
            else {
               m_storage = build( {}, capture( std::forward< As >( as ) )... );
            }
         }
      }
   };

}  // namespace tao::pq

#endif
