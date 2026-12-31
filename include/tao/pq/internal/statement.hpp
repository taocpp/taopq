// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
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

   template< statement_type T >
   [[nodiscard]] auto checked_prepared_name( T& input )
   {
      if constexpr( text_type< T > ) {
         return prepared( input ).name();
      }
      else if constexpr( std::same_as< std::remove_cvref_t< T >, prepared > ) {
         // An empty moved-from name must never select libpq's unnamed statement.
         if( input.name().empty() ) {
            throw std::invalid_argument( "empty prepared statement name" );
         }
         return borrowed_text{ input.name().c_str() };
      }
      else {
         // The literal operator guarantees a trailing NUL beyond the view.
         return borrowed_text{ input.name().data() };
      }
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
         if constexpr( is_prepared ) {
            return checked_prepared_name( source );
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
