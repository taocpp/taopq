// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PREPARED_HPP
#define TAO_PQ_PREPARED_HPP

#include <concepts>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   namespace internal
   {
      template< text_type T >
      [[nodiscard]] constexpr auto checked_prepared_name_view( T& name ) -> std::string_view
      {
         const auto view = checked_text_view( name );
         if( view.empty() ) {
            throw std::invalid_argument( "empty prepared statement name" );
         }
         return view;
      }
   }  // namespace internal

   class prepared_literal;

   namespace literals
   {
      [[nodiscard]] consteval auto operator""_prepared( const char* name, std::size_t size ) -> prepared_literal;
   }

   class prepared_literal final
   {
   private:
      std::string_view m_name;

      friend consteval auto literals::operator""_prepared( const char*, std::size_t ) -> prepared_literal;

      explicit constexpr prepared_literal( const std::string_view name ) noexcept
         : m_name( name )
      {}

   public:
      [[nodiscard]] constexpr auto name() const noexcept -> std::string_view
      {
         return m_name;
      }
   };

   namespace literals
   {
      consteval auto operator""_prepared( const char* name, const std::size_t size ) -> prepared_literal
      {
         const std::string_view value( name, size );
         const auto checked = internal::checked_prepared_name_view( value );
         // An explicit call to the literal operator must also supply a terminated name.
         if( name[ size ] != '\0' ) {
            throw std::invalid_argument( "prepared statement name must be NUL-terminated" );
         }
         return prepared_literal( checked );
      }
   }  // namespace literals

   // Owns the name only. The statement itself belongs to the PostgreSQL session.
   class prepared final
   {
   private:
      std::string m_name;

      // Keep the original T, but pass the name by reference. Clang's analyzer treats
      // forwarding an lvalue string as invalidating SQL borrowed from the same buffer.
      template< text_type T >
      [[nodiscard]] static auto validated_name( T& name ) -> std::string
      {
         const auto view = internal::checked_prepared_name_view( name );
         if constexpr( std::same_as< T, std::string > ) {
            return std::move( name );
         }
         else {
            return std::string( view );
         }
      }

   public:
      explicit prepared( const prepared_literal literal )
         : m_name( literal.name() )
      {}

      template< text_type T >
      explicit prepared( T&& name )
         : m_name( validated_name< T >( name ) )
      {}

      [[nodiscard]] auto name() const& noexcept -> const std::string&
      {
         return m_name;
      }

      [[nodiscard]] auto name() && noexcept -> std::string
      {
         return std::move( m_name );
      }

      [[nodiscard]] auto name() const&& -> std::string
      {
         return m_name;
      }
   };

}  // namespace tao::pq

#endif
