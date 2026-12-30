// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "parameter_type.hpp"

#include "utils/parameter_types.hpp"

#include <cstddef>
#include <tuple>
#include <utility>

namespace
{
   using example::rvalue_only;
   using tao::pq::test::all_calls;
   using tao::pq::test::check_argument;
   using tao::pq::test::check_statement_parameters;

   template< std::size_t... Is >
   void check_wide_arguments( tao::pq::connection& c,
                              tao::pq::transaction& tr,
                              tao::pq::table_writer& writer,
                              tao::pq::nonblocking_table_writer& async_writer,
                              std::index_sequence< Is... > )
   {
      using tuple = std::tuple< decltype( Is )... >;
      static_assert( check_argument< tuple&, all_calls, sizeof...( Is ) >() );
      static_assert( check_argument< tuple, all_calls, sizeof...( Is ) >() );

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
      using list = tao::pq::parameter<>&;
      check_statement_parameters< true, tao::pq::prepared, int, rvalue_only, int >();
      check_statement_parameters< false, tao::pq::prepared, int, missing_value, int >();
      check_statement_parameters< true, tao::pq::prepared, example::const_input, list, example::const_input >();
      check_statement_parameters< false, tao::pq::prepared, rvalue_only, list, int >();
      check_statement_parameters< false, tao::pq::prepared, int, list, rvalue_only >();

      c.execute( "SELECT " + tao::pq::placeholders( 33 ), wide_parameter< 32 >{}, 42 );
      writer.insert( wide_parameter< 32 >{}, 42 );
      async_writer.insert( wide_parameter< 32 >{}, 42 );
      check_wide_arguments( c, tr, writer, async_writer, std::make_index_sequence< 32 >{} );
   }
}  // namespace
