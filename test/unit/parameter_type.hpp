// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_UNIT_PARAMETER_TYPE_HPP
#define SRC_TEST_UNIT_PARAMETER_TYPE_HPP

#include "utils/parameter_traits.hpp"

#include <concepts>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>

#include <tao/pq.hpp>

template< std::size_t Width >
struct wide_parameter
{};

template< std::size_t Width >
struct tao::pq::parameter_traits< wide_parameter< Width > >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const wide_parameter< Width >& )
      : tao::pq::parameter_traits< int >( 0 )
   {}

   static constexpr std::size_t columns = Width;
};

struct missing_value
{};

template<>
struct tao::pq::parameter_traits< missing_value >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( missing_value );
   static constexpr std::size_t columns = 3;

   template< std::size_t I >
      requires( I != 1 )
   auto value() const -> const char*;
};

namespace tao::pq::test
{
   // On these toolchains a fold in libstdc++'s tuple exceeds Clang's default nesting limit at 257.
   // clang-format off
#if defined( __clang__ ) && ( __clang_major__ < 21 ) && \
    defined( _GLIBCXX_RELEASE ) && \
    ( ( __clang_major__ >= 17 ) || ( _GLIBCXX_RELEASE == 13 ) )
   // clang-format on
   using wide_indices = std::make_index_sequence< 256 >;
#else
   using wide_indices = std::make_index_sequence< 257 >;
#endif

   void check_wide_binding();

   template< bool Expected, typename S, typename... As >
   consteval void check_statement_parameters()
   {
      using namespace tao::pq;
      static_assert( requires( connection& c, const S& s ) {
         { c.execute( s, std::declval< As >()... ) } -> std::same_as< result >;
      } == Expected );
      static_assert( requires( connection_pool& pool, const S& s ) {
         { pool.execute( s, std::declval< As >()... ) } -> std::same_as< result >;
      } == Expected );
      static_assert( requires( transaction& tr, const S& s ) {
         { tr.execute( s, std::declval< As >()... ) } -> std::same_as< result >;
      } == Expected );
      static_assert( requires( transaction& tr, const S& s ) { tr.send( s, std::declval< As >()... ); } == Expected );
      static_assert( requires( pipeline& pl, const S& s ) { pl.send( s, std::declval< As >()... ); } == Expected );
      using parent = const std::shared_ptr< transaction >&;
      static_assert( std::constructible_from< table_reader, parent, const S&, As... > == Expected );
      static_assert( std::constructible_from< table_writer, parent, const S&, As... > == Expected );
      static_assert( requires( parent tr, const S& s ) { table_reader::start( tr, s, std::declval< As >()... ); } == Expected );
      static_assert( requires( parent tr, const S& s ) { table_writer::start( tr, s, std::declval< As >()... ); } == Expected );
   }

   template< typename T, calls Expected, std::size_t Columns = 1 >
   consteval auto check_public_api() -> bool
   {
      using namespace tao::pq;
      static_assert( check_argument< T, Expected, Columns >() );
      check_statement_parameters< Expected.direct, std::string, T >();
      // A dynamic list anywhere in the pack changes how all arguments are bound.
      check_statement_parameters< Expected.bind, std::string, parameter<>&, T >();
      check_statement_parameters< Expected.bind, std::string, T, parameter<>& >();
      static_assert( std::constructible_from< parameter<>, T > == Expected.bind );
      static_assert( requires( parameter<>& p ) { p.reset( std::declval< T >() ); } == Expected.bind );
      static_assert( requires( parameter<>& p ) { p.bind_placeholders( std::declval< T >() ); } == Expected.bind );
      static_assert( requires( parameter<>& p ) { p.bind_placeholder( std::declval< T >() ); } == ( Expected.bind && Columns == 1 ) );
      return true;
   }
}  // namespace tao::pq::test

#endif
