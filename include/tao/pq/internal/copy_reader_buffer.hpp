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
   struct copy_reader_buffer
   {
      std::size_t m_columns = 0;
      std::unique_ptr< char, decltype( &PQfreemem ) > m_buffer{ nullptr, &PQfreemem };
      std::size_t m_buffer_size = 0;
      std::unique_ptr< const char*[] > m_fields;
      bool m_has_row = false;
      bool m_binary = false;
      // Callbacks can run after libpq replaces the buffer but before we know its size.
      bool m_busy = true;

      void invalidate_row() noexcept
      {
         m_has_row = false;
         m_buffer_size = 0;
      }

      void clear_buffer() noexcept
      {
         invalidate_row();
         m_buffer.reset();
      }

      void require_text() const
      {
         if( m_binary ) {
            throw std::logic_error( "cannot read typed rows from binary COPY, use raw reads" );
         }
      }

      [[nodiscard]] auto parse_if_buffered() -> bool;
      void decode_row();

      void ensure_row() const
      {
         if( !m_has_row ) {
            throw std::logic_error( "COPY reader has no current row" );
         }
      }
   };

}  // namespace tao::pq::internal

#endif
