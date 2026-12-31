// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_COPY_PARSER_HPP
#define TAO_PQ_INTERNAL_COPY_PARSER_HPP

#include <cstddef>
#include <span>
#include <string_view>

#include <libpq-fe.h>

namespace tao::pq::internal
{
   [[nodiscard]] auto parse_copy_count( std::string_view tag ) -> std::size_t;

   [[noreturn]] void throw_copy_start_error( const PGresult* result, bool reader );

   // Borrow the final PGresult after the entire COPY response has been consumed.
   [[nodiscard]] auto check_copy_result( PGresult* result ) -> std::size_t;

   // Decode one complete default text COPY row in place. Discard both spans' contents on failure.
   void parse_copy_row( std::span< char > buffer, std::span< const char* > fields );

}  // namespace tao::pq::internal

#endif
