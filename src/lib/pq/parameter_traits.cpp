// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/parameter_traits.hpp>

#include <string>
#include <string_view>

namespace tao::pq::internal
{
   namespace
   {
      void append_escaped( std::string& buffer, std::string_view data, const std::string_view special )
      {
         while( true ) {
            const auto n = data.find_first_of( special );
            if( n == std::string_view::npos ) {
               buffer += data;
               return;
            }
            buffer += data.substr( 0, n );
            buffer += '\\';
            buffer += data[ n ];
            data.remove_prefix( n + 1 );
         }
      }

   }  // namespace

   void array_append( std::string& buffer, const std::string_view data )
   {
      // Quoting preserves whitespace and distinguishes every spelling of "NULL" from SQL NULL.
      buffer += '"';
      append_escaped( buffer, data, "\\\"" );
      buffer += '"';
   }

   void table_writer_append( std::string& buffer, const std::string_view data )
   {
      append_escaped( buffer, data, "\b\f\n\r\t\v\\" );
   }

}  // namespace tao::pq::internal
