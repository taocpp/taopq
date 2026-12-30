// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PREPARED_HPP
#define TAO_PQ_PREPARED_HPP

#include <concepts>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   namespace internal
   {
      constexpr void check_prepared_name( const std::string_view name )
      {
         if( name.empty() ) {
            throw std::invalid_argument( "empty prepared statement name" );
         }
         if( ( name.front() >= '0' ) && ( name.front() <= '9' ) ) {
            throw std::invalid_argument( "prepared statement name must not start with a digit" );
         }
         if( name.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_" ) != std::string_view::npos ) {
            throw std::invalid_argument( "prepared statement name may contain only ASCII letters, digits and underscores" );
         }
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
         internal::check_prepared_name( value );
         // An explicit call to the literal operator must also supply a terminated name.
         if( name[ size ] != '\0' ) {
            throw std::invalid_argument( "prepared statement name must be NUL-terminated" );
         }
         return prepared_literal( value );
      }
   }  // namespace literals

   // Owns the name only. The statement itself belongs to the PostgreSQL session.
   class prepared final
   {
   private:
      std::string m_name;

      static void check_name( std::string_view name );

      // Keep the original T, but pass the name by reference. Clang's analyzer treats
      // forwarding an lvalue string as invalidating SQL borrowed from the same buffer.
      template< text_type T >
      [[nodiscard]] static auto validated_name( T& name ) -> std::string
      {
         using type = std::remove_cvref_t< T >;
         if constexpr( std::same_as< type, std::string > || std::same_as< type, std::string_view > ) {
            check_name( name );
            if constexpr( std::same_as< T, std::string > ) {
               return std::move( name );
            }
            else {
               return std::string( name );
            }
         }
         else {
            const auto* text = internal::checked_c_str( name );
            check_name( text );
            return text;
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
