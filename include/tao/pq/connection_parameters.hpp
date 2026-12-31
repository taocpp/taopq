// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_CONNECTION_PARAMETERS_HPP
#define TAO_PQ_CONNECTION_PARAMETERS_HPP

#include <cstddef>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   // The by-value assignment operator handles both copy and move assignment.
   class connection_parameters final  // NOLINT(cppcoreguidelines-special-member-functions)
   {
   public:
      class entry final
      {
         friend class connection;

         const std::string m_keyword;
         const std::string m_value;

      public:
         template< text_type K, text_type V >
         entry( K&& keyword, V&& value )
            : m_keyword( internal::checked_text_view( keyword ) ),
              m_value( internal::checked_text_view( value ) )
         {
            if( m_keyword.empty() ) {
               throw std::invalid_argument( "empty connection parameter keyword" );
            }
         }
      };

   private:
      friend class connection;

      std::vector< entry > m_entries;

   public:
      connection_parameters() = default;

      connection_parameters( const std::initializer_list< entry > entries )
         : m_entries( entries )
      {}

      connection_parameters( const connection_parameters& ) = default;
      connection_parameters( connection_parameters&& ) noexcept = default;

      // Copy the entire configuration before replacing any of its settings.
      auto operator=( connection_parameters other ) noexcept -> connection_parameters&
      {
         m_entries.swap( other.m_entries );
         return *this;
      }

      template< text_type K, text_type V >
      void add( K&& keyword, V&& value )
      {
         m_entries.emplace_back( keyword, value );
      }

      [[nodiscard]] auto empty() const noexcept -> bool
      {
         return m_entries.empty();
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         return m_entries.size();
      }
   };

}  // namespace tao::pq

#endif
