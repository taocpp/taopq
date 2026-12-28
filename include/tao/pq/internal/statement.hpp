// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_STATEMENT_HPP
#define TAO_PQ_INTERNAL_STATEMENT_HPP

#include <concepts>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <tao/pq/prepared.hpp>
#include <tao/pq/statement_type.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq::internal
{
   struct deadline;

   // The literal operator guarantees a trailing NUL beyond the view.
   [[nodiscard]] constexpr auto literal_name( const prepared_literal id ) noexcept -> const char*
   {
      return id.name().data();
   }

   // Borrows from the checked statement or the caller through conversion and callbacks.
   struct statement
   {
      const char* value;
      bool is_prepared = false;
      const deadline* end = nullptr;
   };

   template< statement_type S >
   class checked_statement
   {
   private:
      static constexpr bool is_prepared = !text_type< S >;

      [[nodiscard]] static auto check( S& source )
      {
         if constexpr( std::same_as< std::remove_cv_t< S >, prepared_literal > ) {
            return borrowed_text{ literal_name( source ) };
         }
         else if constexpr( is_prepared ) {
            // An empty moved-from name must never select libpq's unnamed statement.
            if( source.name().empty() ) {
               throw std::invalid_argument( "empty prepared statement name" );
            }
            return borrowed_text{ source.name().c_str() };
         }
         else {
            return checked_text( source );
         }
      }

      decltype( check( std::declval< S& >() ) ) m_text;

   public:
      explicit checked_statement( S& source )
         : m_text( check( source ) )
      {}

      [[nodiscard]] auto get() const noexcept -> statement
      {
         return { m_text.c_str(), is_prepared };
      }
   };

}  // namespace tao::pq::internal

#endif
