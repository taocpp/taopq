// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "parameter_type.hpp"

#include "utils/parameter_types.hpp"

#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace
{
   using namespace tao::pq::test;

   template< bool Expected, typename S, typename... As >
   consteval void check_parameter_count()
   {
      check_statement_parameters< Expected, S, const As&... >();
   }

   template< typename S >
   consteval auto check_parameter_limits() -> bool
   {
      using excessive = wide_parameter< PQ_QUERY_PARAM_MAX_LIMIT + 1 >;
      using huge = wide_parameter< std::numeric_limits< std::size_t >::max() >;
      // Cross Clang's expression nesting limit and reuse one set of column checks.
      constexpr std::size_t block_width = ( PQ_QUERY_PARAM_MAX_LIMIT + 1 ) / 4;
      using block = wide_parameter< block_width >;
      static_assert( check_argument< block, all_calls, block_width >() );
      static_assert( check_argument< std::tuple< block, block, block, block >, calls{} >() );
      static_assert( check_public_api< excessive, calls{} >() );
      static_assert( check_argument< std::optional< excessive >, calls{} >() );
      static_assert( check_argument< example::record< excessive >, calls{} >() );
      static_assert( check_argument< example::converted< excessive >, calls{} >() );

      // Check the protocol boundary without instantiating 65,535 sets of accessors.
      using tao::pq::internal::valid_parameter_count;
      using wide = wide_parameter< PQ_QUERY_PARAM_MAX_LIMIT - 2 >;
      static_assert( valid_parameter_count< wide, std::pair< int, int > > );
      static_assert( !valid_parameter_count< wide, std::pair< int, int >, int > );
      static_assert( !valid_parameter_count< huge, int > );

      check_parameter_count< true, S >();
      check_parameter_count< false, S, block, block, block, block >();
      check_parameter_count< false, S, block, tao::pq::parameter< 1 >, block, block, block >();
      check_parameter_count< false, S, huge, int >();
      check_parameter_count< false, S, std::pair< huge, std::pair< int, int > > >();
      // A dynamic list can be partially filled, even when its capacity is the protocol limit.
      check_parameter_count< true, S, tao::pq::parameter< PQ_QUERY_PARAM_MAX_LIMIT >, int >();
      return true;
   }

   static_assert( check_parameter_limits< std::string >() );
   static_assert( check_parameter_limits< tao::pq::prepared >() );
}  // namespace
