// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_COPY_WRITER_BUFFER_HPP
#define TAO_PQ_INTERNAL_COPY_WRITER_BUFFER_HPP

#include <cstddef>
#include <initializer_list>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/internal/gen.hpp>
#include <tao/pq/parameter_traits.hpp>

namespace tao::pq::internal
{
   template< typename traits_t, std::size_t... Is >
   consteval auto has_copy_columns( std::index_sequence< Is... > ) -> bool
   {
      return all_true( { has_copy_to< traits_t, Is >... } );
   }

   template< typename T >
   concept copy_parameter = parameter_type_direct< T > && has_copy_columns< parameter_traits< std::decay_t< T > > >( std::make_index_sequence< parameter_traits< std::decay_t< T > >::columns >() );

   template< typename... As >
   concept copy_parameters = ( sizeof...( As ) >= 1 ) && all_true( { copy_parameter< As >... } );

   template< typename... As >
   inline constexpr std::size_t copy_columns = column_count( { parameter_traits< std::decay_t< As > >::columns... } );

   template< std::size_t... Os, std::size_t... Is >
   void insert_indexed( std::string& buffer, std::index_sequence< Os... > /*unused*/, std::index_sequence< Is... > /*unused*/, const auto&... ts )
   {
      buffer.clear();
      const auto tuple = std::tie( ts... );
      // List initialization preserves column order without hitting Clang's fold nesting limit.
      static_cast< void >( std::initializer_list< int >{ ( std::get< Os >( tuple ).template copy_to< Is >( buffer ), buffer += '\t', 0 )... } );
      buffer.back() = '\n';
   }

   template< typename... Ts >
   void serialize_copy_row( std::string& buffer, const Ts&... ts )
   {
      using gen = internal::gen< Ts::columns... >;
      internal::insert_indexed( buffer, typename gen::outer_sequence(), typename gen::inner_sequence(), ts... );
   }

   void check_copy_abort( const PGresult* result );

}  // namespace tao::pq::internal

#endif
