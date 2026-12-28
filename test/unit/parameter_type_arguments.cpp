// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "parameter_type.hpp"

#include "utils/parameter_types.hpp"

#include <cstddef>
#include <utility>

namespace
{
   using example::rvalue_only;
   using tao::pq::test::wide_indices;

   template< std::size_t... Is >
   void check_wide_arguments( tao::pq::connection& c,
                              tao::pq::transaction& tr,
                              tao::pq::table_writer& writer,
                              tao::pq::nonblocking_table_writer& async_writer,
                              std::index_sequence< Is... > )
   {
      // Direct SQL and COPY both form a tuple of references with std::tie().
      const auto sql = "SELECT " + tao::pq::placeholders( sizeof...( Is ) );
      const tao::pq::parameter<> empty;
      c.execute( sql, Is... );
      tr.send( sql, Is..., empty );
      writer.insert( Is... );
      async_writer.insert( Is... );

      static_assert( !requires( tao::pq::parameter< sizeof...( Is ) + 1 >& p ) { p.bind( Is..., missing_value{} ); } );
      static_assert( !requires { c.execute( sql, Is..., missing_value{} ); } );
      static_assert( !requires { tr.send( sql, Is..., rvalue_only{}, empty ); } );
      const example::number< false, false > sql_only{ 1 };
      static_assert( !requires { writer.insert( Is..., sql_only ); } );
      static_assert( !requires { async_writer.insert( Is..., sql_only ); } );
   }

   [[maybe_unused]] void check_expansion( tao::pq::connection& c,
                                          tao::pq::transaction& tr,
                                          tao::pq::table_writer& writer,
                                          tao::pq::nonblocking_table_writer& async_writer )
   {
      // Two arguments expand to 257 fields, exceeding Clang 16's default fold limit.
      c.execute( "SELECT " + tao::pq::placeholders( 257 ), wide_parameter< 256 >{}, 42 );
      writer.insert( wide_parameter< 256 >{}, 42 );
      async_writer.insert( wide_parameter< 256 >{}, 42 );
      check_wide_arguments( c, tr, writer, async_writer, wide_indices{} );
   }
}  // namespace
