// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_FROM_CHARS_HPP
#define TAO_PQ_INTERNAL_FROM_CHARS_HPP

#include <charconv>
#include <string_view>
#include <system_error>
#include <type_traits>

#include <tao/pq/internal/conversion.hpp>
#include <tao/pq/internal/demangle.hpp>

namespace tao::pq::internal
{
   template< typename T, typename Target = T >
   [[nodiscard]] constexpr auto from_chars( const std::string_view value ) -> T
   {
      T result;
      const auto [ ptr, ec ] = std::from_chars( value.data(), value.data() + value.size(), result );
      if( ( ec == std::errc() ) && ( ptr == ( value.data() + value.size() ) ) ) {
         return result;
      }
      if constexpr( std::is_unsigned_v< T > ) {
         if( value.starts_with( '-' ) ) {
            throw conversion_failure( value_message( demangle< Target >(), "unexpected minus sign", value ) );
         }
      }
      throw conversion_failure( number_message( demangle< Target >(), value, ec ) );
   }

}  // namespace tao::pq::internal

#endif
