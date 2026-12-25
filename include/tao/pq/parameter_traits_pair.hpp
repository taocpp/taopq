// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_PAIR_HPP
#define TAO_PQ_PARAMETER_TRAITS_PAIR_HPP

#include <utility>

#include <tao/pq/internal/composite_parameter_traits.hpp>
#include <tao/pq/parameter_traits.hpp>

template< tao::pq::internal::parameter_component T, tao::pq::internal::parameter_component U >
struct tao::pq::parameter_traits< std::pair< T, U > >
   : internal::composite_parameter_traits< std::pair, T, U >
{
   using internal::composite_parameter_traits< std::pair, T, U >::composite_parameter_traits;
};

#endif
