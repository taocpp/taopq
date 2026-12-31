// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/oid.hpp>

#include <format>
#include <limits>
#include <ostream>
#include <string_view>
#include <type_traits>

static_assert( std::is_same_v< decltype( tao::pq::builtin_type_name( tao::pq::oid::int4 ) ), std::string_view > );
static_assert( noexcept( tao::pq::builtin_type_name( tao::pq::oid::uuid ) ) );
static_assert( tao::pq::builtin_type_name( tao::pq::oid::int4 ) == "int4" );
static_assert( tao::pq::builtin_type_name( tao::pq::oid::boolean ) == "bool" );
static_assert( tao::pq::builtin_type_name( tao::pq::oid::int4_array ) == "_int4" );
static_assert( tao::pq::builtin_type_name( tao::pq::oid::boolean_array ) == "_bool" );
static_assert( tao::pq::builtin_type_name( tao::pq::oid::invalid ).empty() );
static_assert( tao::pq::builtin_type_name( static_cast< tao::pq::oid >( 123456 ) ).empty() );
static_assert( tao::pq::builtin_type_name( static_cast< tao::pq::oid >( std::numeric_limits< Oid >::max() ) ).empty() );

namespace
{
   using tao::pq::builtin_array_type;
   using tao::pq::builtin_element_type;
   using tao::pq::oid;

   static_assert( std::is_same_v< decltype( builtin_array_type( oid::int4 ) ), oid > );
   static_assert( std::is_same_v< decltype( builtin_element_type( oid::int4_array ) ), oid > );
   static_assert( noexcept( builtin_array_type( oid::int4 ) ) );
   static_assert( noexcept( builtin_element_type( oid::int4_array ) ) );
   static_assert( builtin_array_type( oid::int4 ) == oid::int4_array );
   static_assert( builtin_element_type( oid::int4_array ) == oid::int4 );
   static_assert( builtin_array_type( oid::int4_array ) == oid::invalid );
   static_assert( builtin_element_type( oid::name ) == oid::invalid );
   static_assert( builtin_element_type( oid::bytea ) == oid::invalid );
   static_assert( builtin_element_type( oid::int4range ) == oid::invalid );
   static_assert( builtin_element_type( oid::int4multirange ) == oid::invalid );
   static_assert( builtin_array_type( oid::invalid ) == oid::invalid );
   static_assert( builtin_element_type( oid::invalid ) == oid::invalid );
   static_assert( builtin_array_type( static_cast< oid >( 123456 ) ) == oid::invalid );
   static_assert( builtin_element_type( static_cast< oid >( 123456 ) ) == oid::invalid );
   static_assert( builtin_array_type( static_cast< oid >( std::numeric_limits< Oid >::max() ) ) == oid::invalid );
   static_assert( builtin_element_type( static_cast< oid >( std::numeric_limits< Oid >::max() ) ) == oid::invalid );

}  // namespace

// Check oid.hpp before another enum header can provide formatting support.
static_assert( std::is_default_constructible_v< std::formatter< tao::pq::oid > > );
#ifdef __cpp_lib_format_ranges
static_assert( std::formattable< tao::pq::oid, char > );
#endif
static_assert( requires( std::ostream& out, tao::pq::oid id ) { out << id; } );

#include <tao/pq/copy_read_status.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/session_reset.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cstdint>
#include <ios>
#include <iterator>
#include <sstream>
#include <string>

namespace
{
   // An unrelated overload hides global insertion operators during ordinary lookup.
   struct entry
   {};

   auto operator<<( std::ostream& out, entry ) -> std::ostream&
   {
      return out << "entry";
   }

   void check( const auto value, const std::string_view expected )
   {
      TEST_ASSERT( std::format( "{}", value ) == expected );
      std::ostringstream stream;
      stream << value;
      TEST_ASSERT( stream.str() == expected );
   }

   void run()
   {
      std::ostringstream mixed;
      mixed << entry{} << ' ' << tao::pq::oid::int4 << ' ' << tao::pq::poll::status::readable;
      TEST_ASSERT( mixed.str() == "entry 23 readable" );

      using namespace tao::pq;
      static_assert( std::is_same_v< std::underlying_type_t< session_reset >, std::uint8_t > );
      static_assert( std::is_same_v< std::underlying_type_t< copy_read_status >, std::uint8_t > );
      check( session_reset::preserve, "preserve" );
      check( session_reset::discard_all, "discard_all" );
      check( static_cast< session_reset >( 255 ), "<unknown>" );
      check( copy_read_status::pending, "pending" );
      check( copy_read_status::row, "row" );
      check( copy_read_status::done, "done" );
      check( static_cast< copy_read_status >( 255 ), "<unknown>" );

      static_assert( std::is_same_v< decltype( taopq_format_as( oid::int4 ) ), Oid > );
      static_assert( noexcept( taopq_format_as( oid::int4 ) ) );
      static_assert( taopq_format_as( oid::int4 ) == 23 );
      check( oid::invalid, "0" );
      check( oid::int4, "23" );
      TEST_ASSERT( std::format( "{} ({})", builtin_type_name( oid::int4 ), oid::int4 ) == "int4 (23)" );
      check( oid::oid, "26" );
      check( oid::uuid, "2950" );
      check( static_cast< oid >( 123456 ), "123456" );
      check( static_cast< oid >( std::numeric_limits< Oid >::max() ), "4294967295" );

      TEST_ASSERT( std::format( "{:06}", oid::int4 ) == "000023" );
      TEST_ASSERT( std::format( "{:>8}", oid::int4 ) == "      23" );
      std::string text;
      std::format_to( std::back_inserter( text ), "{:#x}", oid::int4 );
      TEST_ASSERT( text == "0x17" );
      std::ostringstream stream;
      stream << std::hex << std::showbase << oid::int4;
      TEST_ASSERT( stream.str() == "0x17" );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
