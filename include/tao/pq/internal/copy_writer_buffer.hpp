// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_COPY_WRITER_BUFFER_HPP
#define TAO_PQ_INTERNAL_COPY_WRITER_BUFFER_HPP

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/binary.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/gen.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq::internal
{
   template< text_type T >
   [[nodiscard]] auto copy_input_view( T& data ) -> std::string_view
   {
      if constexpr( std::is_pointer_v< std::decay_t< T > > ) {
         return checked_text_view( data );
      }
      else {
         return data;
      }
   }

   [[nodiscard]] inline auto copy_input_view( const binary_view data ) noexcept -> std::string_view
   {
      if( data.empty() ) {
         return {};
      }
      return { reinterpret_cast< const char* >( data.data() ), data.size() };
   }

   template< typename Traits, std::size_t... Is >
   consteval auto has_copy_columns( std::index_sequence< Is... > ) -> bool
   {
      return ( has_copy_to< Traits, Is > && ... );
   }

   template< typename T >
   concept copy_parameter = parameter_type_direct< T > && has_copy_columns< parameter_traits< std::decay_t< T > > >( std::make_index_sequence< parameter_traits< std::decay_t< T > >::columns >() );

   template< typename... As >
   concept copy_parameters = ( sizeof...( As ) >= 1 ) && ( copy_parameter< As > && ... );

   template< typename... As >
   inline constexpr std::size_t copy_columns = ( parameter_traits< std::decay_t< As > >::columns + ... );

   template< std::size_t... Os, std::size_t... Is >
   void insert_indexed( std::string& buffer, std::index_sequence< Os... > /*unused*/, std::index_sequence< Is... > /*unused*/, const auto&... ts )
   {
      buffer.clear();
      const auto tuple = std::tie( ts... );
      ( ( std::get< Os >( tuple ).template copy_to< Is >( buffer ), buffer += '\t' ), ... );
      buffer.back() = '\n';
   }

   template< typename... As >
   void serialize_copy_row( const connection& c, std::string& buffer, As&&... as )
   {
      const callback_guard guard( c );
      using gen = internal::gen< parameter_traits< std::decay_t< As > >::columns... >;
      internal::insert_indexed( buffer, typename gen::outer_sequence(), typename gen::inner_sequence(), parameter_traits< std::decay_t< As > >( std::forward< As >( as ) )... );
   }

   void check_copy_insert( bool is_binary, std::size_t expected, std::optional< std::size_t > columns );
   void check_copy_abort( const PGresult* result );

}  // namespace tao::pq::internal

#endif
