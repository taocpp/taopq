// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_COPY_WRITER_BUFFER_HPP
#define TAO_PQ_INTERNAL_COPY_WRITER_BUFFER_HPP

#include <cstddef>
#include <string>
#include <tuple>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/internal/gen.hpp>

namespace tao::pq::internal
{
   template< std::size_t... Os, std::size_t... Is >
   void insert_indexed( std::string& buffer, std::index_sequence< Os... > /*unused*/, std::index_sequence< Is... > /*unused*/, const auto&... ts )
   {
      buffer.clear();
#if defined( __cpp_pack_indexing ) && ( __cplusplus >= 202603L )
      ( ( ts...[ Os ].template copy_to< Is >( buffer ), buffer += '\t' ), ... );
#else
      const auto tuple = std::tie( ts... );
      ( ( std::get< Os >( tuple ).template copy_to< Is >( buffer ), buffer += '\t' ), ... );
#endif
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
