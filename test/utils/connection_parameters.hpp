// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_CONNECTION_PARAMETERS_HPP
#define SRC_TEST_CONNECTION_PARAMETERS_HPP

#include <memory>
#include <stdexcept>
#include <string>

#include <libpq-fe.h>

#include <tao/pq/connection_parameters.hpp>

namespace tao::pq::internal
{
   // Use the same test database for conninfo strings and URIs.
   inline auto test_parameters( const std::string& info, connection_parameters params = {} ) -> connection_parameters
   {
      const std::unique_ptr< PQconninfoOption, decltype( &PQconninfoFree ) > options( PQconninfoParse( info.c_str(), nullptr ), &PQconninfoFree );
      if( !options ) {
         throw std::runtime_error( "cannot parse test connection string" );
      }
      for( auto* option = options.get(); option->keyword; ++option ) {
         if( option->val ) {
            params.add( option->keyword, option->val );
         }
      }
      return params;
   }
}  // namespace tao::pq::internal

#endif
