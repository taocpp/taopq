// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <string>
#include <string_view>

#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/result_traits.hpp>

// Redeclaring an explicit specialization leaves its definition intact.
// With only a partial specialization, this would declare an incomplete type.
template<>
struct tao::pq::parameter_traits< signed char >;

template<>
struct tao::pq::parameter_traits< unsigned char >;

template<>
struct tao::pq::parameter_traits< short >;

template<>
struct tao::pq::parameter_traits< unsigned short >;

template<>
struct tao::pq::parameter_traits< int >;

template<>
struct tao::pq::parameter_traits< unsigned int >;

template<>
struct tao::pq::parameter_traits< long >;

template<>
struct tao::pq::parameter_traits< unsigned long >;

template<>
struct tao::pq::parameter_traits< long long >;

template<>
struct tao::pq::parameter_traits< unsigned long long >;

template<>
struct tao::pq::parameter_traits< float >;

template<>
struct tao::pq::parameter_traits< double >;

template<>
struct tao::pq::parameter_traits< long double >;

template<>
struct tao::pq::parameter_traits< char* >;

template<>
struct tao::pq::parameter_traits< const char* >;

template<>
struct tao::pq::parameter_traits< std::string >;

template<>
struct tao::pq::parameter_traits< std::string_view >;

static_assert( tao::pq::parameter_type_direct< signed char > );
static_assert( tao::pq::parameter_type_direct< unsigned char > );
static_assert( tao::pq::parameter_type_direct< short > );
static_assert( tao::pq::parameter_type_direct< unsigned short > );
static_assert( tao::pq::parameter_type_direct< int > );
static_assert( tao::pq::parameter_type_direct< unsigned int > );
static_assert( tao::pq::parameter_type_direct< long > );
static_assert( tao::pq::parameter_type_direct< unsigned long > );
static_assert( tao::pq::parameter_type_direct< long long > );
static_assert( tao::pq::parameter_type_direct< unsigned long long > );
static_assert( tao::pq::parameter_type_direct< float > );
static_assert( tao::pq::parameter_type_direct< double > );
static_assert( tao::pq::parameter_type_direct< long double > );
static_assert( tao::pq::parameter_type_direct< char* > );
static_assert( tao::pq::parameter_type_direct< const char* > );
static_assert( tao::pq::parameter_type_direct< std::string > );
static_assert( tao::pq::parameter_type_direct< std::string_view > );

template<>
struct tao::pq::result_traits< signed char >;

template<>
struct tao::pq::result_traits< unsigned char >;

template<>
struct tao::pq::result_traits< short >;

template<>
struct tao::pq::result_traits< unsigned short >;

template<>
struct tao::pq::result_traits< int >;

template<>
struct tao::pq::result_traits< unsigned int >;

template<>
struct tao::pq::result_traits< long >;

template<>
struct tao::pq::result_traits< unsigned long >;

template<>
struct tao::pq::result_traits< long long >;

template<>
struct tao::pq::result_traits< unsigned long long >;

static_assert( tao::pq::result_type_direct< signed char > );
static_assert( tao::pq::result_type_direct< unsigned char > );
static_assert( tao::pq::result_type_direct< short > );
static_assert( tao::pq::result_type_direct< unsigned short > );
static_assert( tao::pq::result_type_direct< int > );
static_assert( tao::pq::result_type_direct< unsigned int > );
static_assert( tao::pq::result_type_direct< long > );
static_assert( tao::pq::result_type_direct< unsigned long > );
static_assert( tao::pq::result_type_direct< long long > );
static_assert( tao::pq::result_type_direct< unsigned long long > );
