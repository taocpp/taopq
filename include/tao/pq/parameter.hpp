// Copyright (c) 2023-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_HPP
#define TAO_PQ_PARAMETER_HPP

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <format>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/placeholder.hpp>

namespace tao::pq
{
   class parameter;

   namespace internal
   {
      class query_state;

      template< typename A >
      inline constexpr std::size_t fixed_parameter_size = parameter_traits< A >::columns;

      // Dynamic lists are checked at binding time.
      template<>
      inline constexpr std::size_t fixed_parameter_size< parameter > = 0;

      template< typename... As >
      inline constexpr bool valid_parameter_count = fits_parameter_limit( { fixed_parameter_size< std::decay_t< As > >... } );

   }  // namespace internal

   template< typename T >
   concept parameter_type_dynamic = std::same_as< std::remove_cvref_t< T >, parameter > && !std::is_volatile_v< std::remove_reference_t< T > >;

   template< typename T >
   concept parameter_type = parameter_type_direct< T > || parameter_type_dynamic< T >;

   namespace internal
   {
      template< typename... As >
      concept has_dynamic_parameter = ( parameter_type_dynamic< As > || ... );

      // Preserve references and array bounds. A proxy such as vector<bool>::reference
      // can supply the declared value type when it has no direct binding.
      // clang-format off
      template< typename R >
      concept bindable_range = std::ranges::input_range< R > &&
                               !parameter_type_dynamic< std::ranges::range_reference_t< R > > &&
                               ( parameter_type_direct< std::ranges::range_reference_t< R > > ||
                                 ( !std::is_reference_v< std::ranges::range_reference_t< R > > &&
                                   std::convertible_to< std::ranges::range_reference_t< R >, std::ranges::range_value_t< R > > &&
                                   parameter_type_direct< std::ranges::range_value_t< R > > ) );
      // clang-format on

      template< typename... As >
      concept statement_parameters = ( parameter_type< As > && ... ) && valid_parameter_count< As... >;

      inline void check_parameter_size( const std::size_t width, const std::size_t remaining )
      {
         if( width > remaining ) {
            throw std::length_error( std::format( "PostgreSQL parameter limit exceeded (positions required by next binding: {}, remaining: {})", width, remaining ) );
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

      template< typename Allocator = std::allocator< std::byte > >
      struct basic_parameter_arrays
      {
         template< typename T >
         using vector = std::vector< T, typename std::allocator_traits< Allocator >::template rebind_alloc< T > >;

         vector< Oid > types;
         vector< const char* > values;
         vector< int > lengths;
         vector< int > formats;

         explicit basic_parameter_arrays( const Allocator& allocator = {} )
            : types( allocator ),
              values( allocator ),
              lengths( allocator ),
              formats( allocator )
         {}

         [[nodiscard]] auto size() const noexcept -> std::size_t
         {
            return values.size();
         }

         static void grow( auto& array, const std::size_t count )
         {
            // Reserving exactly one more slot on each bind would defeat geometric growth.
            if( count > array.capacity() ) {
               array.reserve( std::clamp< std::size_t >( 2 * array.capacity(), count, PQ_QUERY_PARAM_MAX_LIMIT ) );
            }
         }

         void reserve( const std::size_t columns )
         {
            grow( types, columns );
            grow( values, columns );
            grow( lengths, columns );
            grow( formats, columns );
         }

         void append_columns( const basic_parameter_arrays<>& source )
         {
            types.insert( types.end(), source.types.begin(), source.types.end() );
            values.insert( values.end(), source.values.begin(), source.values.end() );
            lengths.insert( lengths.end(), source.lengths.begin(), source.lengths.end() );
            formats.insert( formats.end(), source.formats.begin(), source.formats.end() );
         }

         template< std::size_t... Is >
         void fill( const auto& t, std::index_sequence< Is... > /*unused*/ )
         {
            const auto offset = size();
            ( types.push_back( std::to_underlying( t.template type< Is >() ) ), ... );
            ( values.push_back( t.template value< Is >() ), ... );
            ( lengths.push_back( t.template length< Is >() ), ... );
            ( formats.push_back( t.template format< Is >() ), ... );
            internal::validate_parameter_lengths( size(), values.data(), lengths.data(), formats.data(), offset );
         }
      };

      struct parameter_storage : basic_parameter_arrays<>
      {
         // One owner per captured binding, which may supply several libpq columns.
         std::vector< std::shared_ptr< const void > > owners;

         void reserve( const std::size_t columns )
         {
            basic_parameter_arrays<>::reserve( columns );
            grow( owners, columns );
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

         void append( const parameter_storage* source )
         {
            if( source ) {
               owners.insert( owners.end(), source->owners.begin(), source->owners.end() );
               append_columns( *source );
            }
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

         template< parameter_type_direct A >
         void append( A&& a )
         {
            using traits_t = parameter_traits< std::decay_t< A > >;
            constexpr auto indices = std::make_index_sequence< traits_t::columns >();
            if constexpr( traits_t::self_contained ) {
               auto traits = std::make_shared< traits_t >( std::forward< A >( a ) );
               fill( *traits, indices );
               owners.push_back( std::move( traits ) );
            }
            else if constexpr( std::same_as< A, std::string > ) {
               auto storage = std::make_shared< std::string >( std::forward< A >( a ) );
               fill( traits_t( *storage ), indices );
               owners.push_back( std::move( storage ) );
            }
            else {
               // Keep implicit conversion temporaries alive until the borrowed bytes are copied.
               capture_values( traits_t( std::forward< A >( a ) ), indices );
            }
         }
      };

   }  // namespace internal

   class parameter
   {
   private:
      friend class internal::query_state;

      using storage = std::unique_ptr< internal::parameter_storage >;
      storage m_storage;

      [[nodiscard]] static auto copy( const internal::parameter_storage* source ) -> storage
      {
         return source ? std::make_unique< internal::parameter_storage >( *source ) : nullptr;
      }

      template< parameter_type A >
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
            pending->reserve( columns );
            pending->append( m_storage.get() );
            fill( *pending );
            m_storage = std::move( pending );
            return;
         }

         const auto previous = size();
         const auto bindings = m_storage->owners.size();
         m_storage->reserve( columns );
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
            auto remaining = max_size() - previous;
            bool self = false;
            const auto check = [ & ]< typename A >( A& a ) {
               internal::count_parameter( a, remaining );
               if constexpr( parameter_type_dynamic< A > ) {
                  self = self || ( this == &a );
               }
            };
            ( check( as ), ... );
            const auto columns = max_size() - remaining;
            std::string sql;
            // At PostgreSQL's parameter limit, even an empty range starting at the next position would throw.
            if( columns == previous ) {
               return sql;
            }
            extend( columns, self, [ & ]( internal::parameter_storage& target ) {
               ( target.append( binding_argument( std::forward< As >( as ) ) ), ... );
               if constexpr( with_placeholders ) {
                  sql = pq::placeholders( { .first = previous + 1, .count = columns - previous } );
               }
            } );
            return sql;
         }
      }

      template< bool with_rows, typename R >
      auto append_range( R& range ) -> std::string
      {
         using reference = std::ranges::range_reference_t< R >;
         constexpr bool direct = parameter_type_direct< reference >;
         using element = std::conditional_t< direct, reference, std::ranges::range_value_t< R > >;
         constexpr auto columns = parameter_traits< std::decay_t< element > >::columns;

         const auto previous = size();
         auto reserve = previous;
         if constexpr( std::ranges::sized_range< R > ) {
            // Compare before narrowing or multiplying a potentially wider count.
            using count_type = std::common_type_t< std::ranges::range_size_t< R >, std::size_t >;
            const auto count = static_cast< count_type >( std::ranges::size( range ) );
            if( count > ( ( max_size() - previous ) / columns ) ) {
               throw std::length_error( std::format( "{} exceeds the PostgreSQL parameter limit (positions per element: {}, remaining: {})", with_rows ? "bind_rows()" : "bind_range()", columns, max_size() - previous ) );
            }
            reserve += static_cast< std::size_t >( count ) * columns;
         }

         auto it = std::ranges::begin( range );
         const auto end = std::ranges::end( range );
         if( it == end ) {
            return {};
         }
         if constexpr( !std::ranges::sized_range< R > ) {
            internal::check_parameter_size( columns, max_size() - previous );
            reserve += columns;
         }

         std::string sql;
         extend( reserve, false, [ & ]( internal::parameter_storage& target ) {
            do {
               if constexpr( !std::ranges::sized_range< R > ) {
                  internal::check_parameter_size( columns, max_size() - target.size() );
               }
               if constexpr( direct ) {
                  target.append( *it );
               }
               else {
                  target.append( static_cast< element >( *it ) );
               }
            } while( ++it != end );
            if constexpr( with_rows ) {
               sql = internal::row_placeholders( { .first = previous + 1, .count = target.size() - previous }, columns );
            }
         } );
         return sql;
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
      template< parameter_type A, parameter_type... As >
         requires( ( sizeof...( As ) != 0 ) || !parameter_type_dynamic< A > )
      explicit parameter( A&& a, As&&... as )
      {
         bind( std::forward< A >( a ), std::forward< As >( as )... );
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         return m_storage ? m_storage->size() : 0;
      }

      [[nodiscard]] static constexpr auto max_size() noexcept -> std::size_t
      {
         return PQ_QUERY_PARAM_MAX_LIMIT;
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

      template< internal::bindable_range R >
      void bind_range( R&& range )
      {
         (void)append_range< false >( range );
      }

      template< internal::bindable_range R >
      [[nodiscard]] auto bind_rows( R&& range ) -> std::string
      {
         return append_range< true >( range );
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
      void reset( As&&... as ) noexcept( sizeof...( As ) == 0 )
      {
         if constexpr( sizeof...( As ) == 0 ) {
            m_storage.reset();
         }
         else if constexpr( ( sizeof...( As ) == 1 ) && internal::has_dynamic_parameter< As... > ) {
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
