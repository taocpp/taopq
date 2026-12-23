// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_COPY_READER_BUFFER_HPP
#define TAO_PQ_INTERNAL_COPY_READER_BUFFER_HPP

#include <cstddef>
#include <memory>
#include <stdexcept>

#include <libpq-fe.h>

namespace tao::pq::internal
{
   class copy_operation;

   struct copy_reader_buffer
   {
      // Only a nonblocking handle can disappear during a row conversion.
      std::weak_ptr< copy_operation > m_owner;
      std::size_t m_columns = 0;
      std::unique_ptr< char, decltype( &PQfreemem ) > m_buffer{ nullptr, &PQfreemem };
      std::size_t m_buffer_size = 0;
      std::unique_ptr< const char*[] > m_fields;
      bool m_has_row = false;
      bool m_binary = false;
      // Callbacks can run after libpq replaces the buffer but before we know its size.
      bool m_busy = true;

      void parse_buffer();

      void ensure_row() const
      {
         if( !m_has_row ) {
            throw std::logic_error( "COPY reader has no current row" );
         }
      }
   };

}  // namespace tao::pq::internal

#endif
