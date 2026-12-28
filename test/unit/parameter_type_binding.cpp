// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "parameter_type.hpp"

#include "utils/expect.hpp"
#include "utils/macros.hpp"

#include <array>
#include <cstddef>
#include <stdexcept>

namespace tao::pq::test
{
   void check_wide_binding()
   {
      // Expand more than Clang 16's default fold limit in a single binding.
      constexpr std::size_t width = 257;
      using wide = wide_parameter< width >;
      tao::pq::parameter< 2 * width > params;
      params.bind( wide{} );
      TEST_ASSERT( params.size() == width );

      const std::array< wide, 2 > values{};
      internal::expect< std::length_error >( [ & ] { params.bind_range( values ); } );
      TEST_ASSERT( params.size() == width );
      params.reset();
      params.bind_range( values );
      TEST_ASSERT( params.size() == params.capacity() );
   }
}  // namespace tao::pq::test
