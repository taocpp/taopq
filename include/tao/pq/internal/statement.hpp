// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_STATEMENT_HPP
#define TAO_PQ_INTERNAL_STATEMENT_HPP

#include <stdexcept>

#include <tao/pq/prepared.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq::internal
{
   // Borrows from the checked statement or the caller through conversion and callbacks.
   struct statement
   {
      const char* value;
      bool is_prepared = false;
   };

   template< text_type T >
   class checked_statement
   {
   private:
      checked_text< T > m_text;
      bool m_prepared = false;

   public:
      explicit checked_statement( T& sql )
         : m_text( sql )
      {}

      explicit checked_statement( const prepared& id )
         : m_text( id.name() ),
           m_prepared( true )
      {
         // An empty moved-from name must never select libpq's unnamed statement.
         if( id.name().empty() ) {
            throw std::invalid_argument( "empty prepared statement name" );
         }
      }

      [[nodiscard]] auto get() const noexcept -> statement
      {
         return { m_text.c_str(), m_prepared };
      }
   };

   checked_statement( const prepared& ) -> checked_statement< const std::string >;

}  // namespace tao::pq::internal

#endif
