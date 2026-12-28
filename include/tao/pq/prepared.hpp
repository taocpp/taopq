// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PREPARED_HPP
#define TAO_PQ_PREPARED_HPP

#include <concepts>
#include <cstddef>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <tao/pq/text_type.hpp>

namespace tao::pq
{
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

   namespace literals
   {
      [[nodiscard]] inline auto operator""_prepared( const char* name, const std::size_t size ) -> prepared
      {
         return prepared( std::string_view( name, size ) );
      }
   }  // namespace literals

}  // namespace tao::pq

#endif
