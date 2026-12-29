// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>
#include <string_view>

#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/result_traits.hpp>

// Incomplete specializations make accidental use in the library a compile error.
// A separately compiled client could otherwise link without a diagnostic.
template<>
struct tao::pq::result_traits< std::size_t >;

template<>
struct tao::pq::parameter_traits< std::string_view >;

#include "../src/lib/pq/connection_notifications.cpp"
#include "../src/lib/pq/result.cpp"
