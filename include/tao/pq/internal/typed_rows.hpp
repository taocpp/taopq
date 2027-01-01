// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_TYPED_ROWS_HPP
#define TAO_PQ_INTERNAL_TYPED_ROWS_HPP

#include <cstddef>
#include <ranges>
#include <string_view>
#include <utility>

#include <tao/pq/internal/check_columns.hpp>

namespace tao::pq::internal
{
   template< typename T, typename R >
   [[nodiscard]] auto typed_rows( R&& rows, const std::size_t columns, const std::string_view source )
   {
      check_columns< T >( columns, source );
      // Deducing the lambda's return type would strip references and top-level cv-qualifiers.
      return std::views::transform( std::forward< R >( rows ), []( const auto& r ) -> T { return r.template get< T >( 0 ); } );
   }

   template< typename T, typename R >
   [[nodiscard]] auto typed_rows( R&& rows, const std::string_view source )
   {
      return typed_rows< T >( std::forward< R >( rows ), rows.columns(), source );
   }

}  // namespace tao::pq::internal

#endif
