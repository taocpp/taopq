// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_HPP
#define TAO_PQ_PARAMETER_HPP

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <format>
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
      class query_state;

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

      // A dynamic list selects the same argument access rules as parameter::bind().
      template< typename... As >
      concept statement_parameters = ( has_dynamic_parameter< As... > ? bindable_parameters< As... > : direct_parameters< As... > ) && valid_parameter_count< As... >;

      inline void check_parameter_size( const std::size_t width, const std::size_t remaining )
      {
         if( width > remaining ) {
            throw std::length_error( std::format( "parameter capacity exceeded (positions required by next binding: {}, remaining: {})", width, remaining ) );
         }
      }

      template< typename A >
      void count_parameter( A& a, std::size_t& remaining )
      {
         std::size_t width;
         if constexpr( parameter_type_dynamic< A > ) {
            width = a.size();
         }
         else {
            width = parameter_traits< std::decay_t< A > >::columns;
         }
         check_parameter_size( width, remaining );
         remaining -= width;
      }

      template< typename Allocator >
      struct basic_parameter_storage
      {
         template< typename T >
         using vector = std::vector< T, typename std::allocator_traits< Allocator >::template rebind_alloc< T > >;

         vector< Oid > types;
         vector< const char* > values;
         vector< int > lengths;
         vector< int > formats;
         // One owner per captured binding, which may supply several libpq columns.
         vector< std::shared_ptr< const void > > owners;

         explicit basic_parameter_storage( const Allocator& allocator = {} )
            : types( allocator ),
              values( allocator ),
              lengths( allocator ),
              formats( allocator ),
              owners( allocator )
         {}

         [[nodiscard]] auto size() const noexcept -> std::size_t
         {
            return values.size();
         }

         void reserve( const std::size_t columns, const std::size_t bindings, const std::size_t limit )
         {
            // Reserving exactly one more slot on each bind would defeat geometric growth.
            const auto grow = [ limit ]( auto& array, const std::size_t count ) {
               if( count > array.capacity() ) {
                  array.reserve( std::clamp( 2 * array.capacity(), count, limit ) );
               }
            };
            grow( types, columns );
            grow( values, columns );
            grow( lengths, columns );
            grow( formats, columns );
            grow( owners, bindings );
         }

         void reserve( const std::size_t columns, const std::size_t limit )
         {
            reserve( columns, columns, limit );
         }

         void rollback( const std::size_t columns, const std::size_t bindings ) noexcept
         {
            const auto truncate = []( auto& array, const std::size_t size ) {
               array.erase( array.begin() + static_cast< std::ptrdiff_t >( size ), array.end() );
            };
            truncate( types, columns );
            truncate( values, columns );
            truncate( lengths, columns );
            truncate( formats, columns );
            truncate( owners, bindings );
         }

         void append_columns( const basic_parameter_storage< std::allocator< std::byte > >& source )
         {
            types.insert( types.end(), source.types.begin(), source.types.end() );
            values.insert( values.end(), source.values.begin(), source.values.end() );
            lengths.insert( lengths.end(), source.lengths.begin(), source.lengths.end() );
            formats.insert( formats.end(), source.formats.begin(), source.formats.end() );
         }

         void append( const basic_parameter_storage* source )
         {
            if( source ) {
               owners.insert( owners.end(), source->owners.begin(), source->owners.end() );
               append_columns( *source );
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
            internal::validate_parameter_lengths( size(), values.data(), lengths.data(), formats.data(), offset );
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

      using parameter_storage = basic_parameter_storage< std::allocator< std::byte > >;

   }  // namespace internal

   template< std::size_t Max >
   class parameter
   {
      static_assert( Max > 0, "parameter<Max> requires a positive capacity" );
      static_assert( Max <= PQ_QUERY_PARAM_MAX_LIMIT, "parameter<Max> exceeds PostgreSQL's limit of 65535 positions" );

   private:
      template< std::size_t >
      friend class parameter;

      friend class internal::query_state;

      using storage = std::unique_ptr< internal::parameter_storage >;
      storage m_storage;

      [[nodiscard]] static auto copy( const internal::parameter_storage* source ) -> storage
      {
         return source ? std::make_unique< internal::parameter_storage >( *source ) : nullptr;
      }

      template< internal::bindable A >
      [[nodiscard]] static auto binding_argument( A&& a ) noexcept -> decltype( auto )
      {
         if constexpr( parameter_type_dynamic< A > ) {
            return a.m_storage.get();
         }
         else {
            return std::forward< A >( a );
         }
      }

      template< typename F >
      void extend( const std::size_t columns, const bool self, F fill )
      {
         if( !m_storage || self ) {
            // Every occurrence of the destination must read the original bindings.
            auto pending = std::make_unique< internal::parameter_storage >();
            pending->reserve( columns, Max );
            pending->append( m_storage.get() );
            fill( *pending );
            m_storage = std::move( pending );
            return;
         }

         const auto previous = size();
         const auto bindings = m_storage->owners.size();
         m_storage->reserve( columns, Max );
         try {
            fill( *m_storage );
         }
         catch( ... ) {
            m_storage->rollback( previous, bindings );
            throw;
         }
      }

      template< bool with_placeholders, typename... As >
      auto append( As&&... as ) noexcept( sizeof...( As ) == 0 ) -> std::string
      {
         if constexpr( sizeof...( As ) == 0 ) {
            return {};
         }
         else {
            const auto previous = size();
            auto remaining = Max - previous;
            bool self = false;
            const auto check = [ & ]< typename A >( A& a ) {
               internal::count_parameter( a, remaining );
               if constexpr( parameter_type_dynamic< A > ) {
                  self = self || m_storage == a.m_storage;
               }
            };
            static_cast< void >( std::initializer_list< int >{ ( check( as ), 0 )... } );
            const auto columns = Max - remaining;
            std::string sql;
            // At PostgreSQL's parameter limit, even pq::placeholders( 0, size() + 1 ) would throw.
            if( columns == previous ) {
               return sql;
            }
            extend( columns, self, [ & ]( internal::parameter_storage& target ) {
               static_cast< void >( std::initializer_list< int >{ ( target.append( binding_argument( std::forward< As >( as ) ) ), 0 )... } );
               if constexpr( with_placeholders ) {
                  sql = pq::placeholders( columns - previous, previous + 1 );
               }
            } );
            return sql;
         }
      }

      template< std::size_t N >
      static void check_capacity( const parameter< N >& source ) noexcept( N <= Max )
      {
         if constexpr( N > Max ) {
            internal::check_parameter_size( source.size(), Max );
         }
      }

   public:
      explicit parameter() noexcept = default;

      parameter( const parameter& p )
         : m_storage( copy( p.m_storage.get() ) )
      {}

      parameter( parameter&& ) noexcept = default;

      ~parameter() = default;

      auto operator=( const parameter& p ) -> parameter&
      {
         if( this != &p ) {
            m_storage = copy( p.m_storage.get() );
         }
         return *this;
      }

      auto operator=( parameter&& ) noexcept -> parameter& = default;

      // A forwarding reference would beat the copy constructor for a mutable parameter list.
      template< typename... As >
         requires( sizeof...( As ) > 0 && ( sizeof...( As ) != 1 || !internal::has_dynamic_parameter< As... > ) && internal::bindable_parameters< As... > )
      explicit parameter( As&&... as )
      {
         bind( std::forward< As >( as )... );
      }

      template< std::size_t N >
      explicit parameter( const parameter< N >& p )
      {
         check_capacity( p );
         m_storage = copy( p.m_storage.get() );
      }

      template< std::size_t N >
      explicit parameter( parameter< N >&& p )
      {
         check_capacity( p );
         m_storage = std::move( p.m_storage );
      }

      template< std::size_t N >
      auto operator=( const parameter< N >& p ) -> parameter&
      {
         check_capacity( p );
         m_storage = copy( p.m_storage.get() );
         return *this;
      }

      template< std::size_t N >
      auto operator=( parameter< N >&& p ) -> parameter&
      {
         check_capacity( p );
         m_storage = std::move( p.m_storage );
         return *this;
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         return m_storage ? m_storage->size() : 0;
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
               throw std::length_error( std::format( "bind_range() exceeds parameter capacity (positions per element: {}, remaining: {})", columns, Max - size() ) );
            }
            reserve += static_cast< std::size_t >( count ) * columns;
         }

         auto it = std::ranges::begin( range );
         const auto end = std::ranges::end( range );
         if( it == end ) {
            return;
         }
         if constexpr( !std::ranges::sized_range< R > ) {
            internal::check_parameter_size( columns, Max - size() );
            reserve += columns;
         }

         extend( reserve, false, [ & ]( internal::parameter_storage& target ) {
            do {
               if constexpr( !std::ranges::sized_range< R > ) {
                  internal::check_parameter_size( columns, Max - target.size() );
               }
               if constexpr( direct ) {
                  target.append( *it );
               }
               else {
                  target.append( static_cast< element >( *it ) );
               }
            } while( ++it != end );
         } );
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
            m_storage.reset();
         }
         else if constexpr( sizeof...( As ) == 1 && internal::has_dynamic_parameter< As... > ) {
            // Binding a list never consumes it, even when passed as an rvalue.
            operator=( as... );
         }
         else {
            *this = parameter( std::forward< As >( as )... );
         }
      }
   };

}  // namespace tao::pq

#endif
