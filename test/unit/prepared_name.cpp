// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/prepared.hpp>

#include "utils/macros.hpp"

#include <concepts>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <tao/pq.hpp>

namespace
{
   using tao::pq::prepared;
   using namespace tao::pq::literals;

   template< typename Target, typename Statement >
   concept can_execute = requires( Target& target, const Statement& statement ) {
      target.execute( statement );
   };

   static_assert( std::copyable< prepared > );
   static_assert( std::same_as< decltype( "find_user"_prepared ), prepared > );
   static_assert( !std::convertible_to< std::string, prepared > );
   static_assert( !std::convertible_to< const char*, prepared > );
   static_assert( !std::convertible_to< prepared, std::string > );
   static_assert( !std::convertible_to< prepared, const char* > );
   static_assert( can_execute< tao::pq::connection, prepared > );
   static_assert( can_execute< tao::pq::transaction, prepared > );
   static_assert( !can_execute< tao::pq::connection_pool, prepared > );
   static_assert( can_execute< tao::pq::connection_pool, std::string > );
   static_assert( !can_execute< tao::pq::connection, std::nullptr_t > );
   static_assert( !can_execute< tao::pq::connection, std::string_view > );

   void check_invalid( const auto& make_name )
   {
      try {
         std::ignore = make_name();
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
      }
   }
}  // namespace

auto main() -> int
{
   std::string name = "lookup_record_by_identifier";
   const prepared original( name );
   name.clear();
   auto copy = original;
   const auto moved = std::move( copy );
   TEST_ASSERT( moved.name() == original.name() );
   TEST_ASSERT( original.name() == "lookup_record_by_identifier" );
   TEST_ASSERT( prepared( std::string( "temporary" ) ).name() == "temporary" );
   TEST_ASSERT( "_Case42"_prepared.name() == "_Case42" );
   check_invalid( [] { return prepared( "" ); } );
   check_invalid( [] { return "2bad"_prepared; } );
   check_invalid( [] { return "has space"_prepared; } );
   check_invalid( [] { return "bad\0name"_prepared; } );
   return 0;
}
