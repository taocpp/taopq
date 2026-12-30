// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_GETENV_HPP
#define SRC_TEST_GETENV_HPP

#include <cstdlib>
#include <format>
#include <stdexcept>
#include <string>

#ifdef _MSC_VER
#include <memory>
#endif

namespace tao::pq::internal
{
   [[nodiscard]] inline auto getenv( const char* name, const char* default_value = nullptr ) -> std::string
   {
#ifdef _MSC_VER
      char* value = nullptr;
      if( ( _dupenv_s( &value, nullptr, name ) == 0 ) && value ) {
         const std::unique_ptr< char, decltype( &std::free ) > owner( value, &std::free );
         return owner.get();
      }
#else
      if( const auto* value = std::getenv( name ) ) {
         return value;
      }
#endif
      if( default_value ) {
         return default_value;
      }
      throw std::runtime_error( std::format( "environment variable not found: {}", name ) );
   }

   [[nodiscard]] inline auto test_database() -> std::string
   {
      auto database = internal::getenv( "TAOPQ_TEST_CONNECTION_STRING", "" );
      if( database.find_first_not_of( " \t\n\r\f\v" ) == std::string::npos ) {
         throw std::runtime_error( "Set TAOPQ_TEST_CONNECTION_STRING to a connection string or URI for a dedicated PostgreSQL test database. Integration tests create and drop tables." );
      }
      return database;
   }

}  // namespace tao::pq::internal

#endif
