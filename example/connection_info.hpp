// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_EXAMPLE_CONNECTION_INFO_HPP
#define TAOPQ_EXAMPLE_CONNECTION_INFO_HPP

#include <cstdlib>
#include <string>

#ifdef _MSC_VER
#include <memory>
#endif

namespace
{
   auto get_env( const char* name ) -> std::string
   {
#ifdef _MSC_VER
      char* value = nullptr;
      std::size_t size = 0;
      if( _dupenv_s( &value, &size, name ) == 0 && value ) {
         const std::unique_ptr< char, decltype( &std::free ) > owner( value, &std::free );
         return owner.get();
      }
#else
      if( const auto* value = std::getenv( name ) ) {
         return value;
      }
#endif
      return {};
   }

   auto connection_info() -> std::string
   {
      auto database = get_env( "TAOPQ_TEST_DATABASE" );
      if( database.empty() ) {
         database = get_env( "PGDATABASE" );
      }
      return database;
   }
}  // namespace

#endif
