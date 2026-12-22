// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PREPARED_HPP
#define TAO_PQ_PREPARED_HPP

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace tao::pq
{
   // Owns the name only. The statement itself belongs to the PostgreSQL session.
   class prepared final
   {
   private:
      friend class connection;

      std::string m_name;

      static void check_name( std::string_view name );

   public:
      explicit prepared( std::string name )
         : m_name( std::move( name ) )
      {
         check_name( m_name );
      }

      [[nodiscard]] auto name() const noexcept -> const std::string&
      {
         return m_name;
      }
   };

   namespace literals
   {
      [[nodiscard]] inline auto operator""_prepared( const char* name, const std::size_t size ) -> prepared
      {
         return prepared( std::string( name, size ) );
      }
   }  // namespace literals

}  // namespace tao::pq

#endif
