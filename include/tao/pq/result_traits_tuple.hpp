// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_RESULT_TRAITS_TUPLE_HPP
#define TAO_PQ_RESULT_TRAITS_TUPLE_HPP

#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/exclusive_scan.hpp>
#include <tao/pq/result_traits.hpp>

template<>
struct tao::pq::result_traits< std::tuple<> >
{
   static constexpr std::size_t size = 0;
};

template< tao::pq::internal::storable_result_element T >
   requires tao::pq::result_type_direct< std::remove_cv_t< T > >
struct tao::pq::result_traits< std::tuple< T > >
   : tao::pq::internal::builtin_result< std::tuple< T > >
{
   using DT = std::remove_cv_t< T >;

   static constexpr std::size_t size = result_traits_size< DT >;
   static constexpr bool self_contained = result_traits_self_contained< DT >;

   [[nodiscard]] static auto null() -> std::tuple< T >
      requires requires { result_traits< DT >::null(); }
   {
      return std::tuple< T >( result_traits< DT >::null() );
   }

private:
   friend struct internal::result_parser;

   [[nodiscard]] static auto parse( const char* value ) -> std::tuple< T >
   {
      return std::tuple< T >( internal::result_parser::convert< DT >( value ) );
   }
};

template< tao::pq::internal::storable_result_element... Ts >
   requires( sizeof...( Ts ) >= 2 || ( tao::pq::result_type_composite< std::remove_cv_t< Ts > > || ... ) ) && ( tao::pq::internal::composite_result_size< Ts... > > 0 )
struct tao::pq::result_traits< std::tuple< Ts... > >
{
   static constexpr std::size_t size = internal::composite_result_size< Ts... >;
   static constexpr bool self_contained = ( result_traits_self_contained< std::remove_cv_t< Ts > > && ... );

   template< typename row_t, std::size_t... Ns >
   [[nodiscard]] static auto from( const row_t& row, std::index_sequence< Ns... > /*unused*/ )
   {
      return std::tuple< Ts... >( row.template get< std::remove_cv_t< Ts > >( Ns )... );
   }

   template< internal::result_row row_t >
      requires( internal::result_type_for< std::remove_cv_t< Ts >, row_t > && ... )
   [[nodiscard]] static auto from( const row_t& row ) -> std::tuple< Ts... >
   {
      return result_traits::from( row, internal::exclusive_scan_t< std::index_sequence< result_traits_size< std::remove_cv_t< Ts > >... > >() );
   }
};

#endif
