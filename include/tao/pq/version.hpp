// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_VERSION_HPP
#define TAO_PQ_VERSION_HPP

#if __has_include( <tao/pq/internal/version.hpp> )
#include <tao/pq/internal/version.hpp>
#else
#error "Missing generated taoPQ headers. Configure with CMake and link taocpp::taopq or add <build-dir>/include to the include path."
#endif

#endif
