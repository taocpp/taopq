// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/copy_read_status.hpp>
#include <tao/pq/session_reset.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <cstdint>
#include <format>
#include <sstream>
#include <string_view>
#include <type_traits>

namespace
{
   void check( const auto value, const std::string_view expected )
   {
      static_assert( std::is_same_v< std::underlying_type_t< decltype( value ) >, std::uint8_t > );
      TEST_ASSERT( std::format( "{}", value ) == expected );
      std::ostringstream stream;
      stream << value;
      TEST_ASSERT( stream.str() == expected );
   }

   void run()
   {
      using namespace tao::pq;
      check( session_reset::preserve, "preserve" );
      check( session_reset::discard_all, "discard_all" );
      check( static_cast< session_reset >( 255 ), "<unknown>" );
      check( copy_read_status::pending, "pending" );
      check( copy_read_status::row, "row" );
      check( copy_read_status::done, "done" );
      check( static_cast< copy_read_status >( 255 ), "<unknown>" );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
