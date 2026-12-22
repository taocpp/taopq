// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/text_type.hpp>

#include <concepts>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   template< typename T, bool Expected >
   consteval void check_text_type()
   {
      static_assert( text_type< T > == Expected );
      static_assert( requires( connection& c, T&& t ) { c.prepare( std::forward< T >( t ), "SELECT 1" ); } == Expected );
      static_assert( std::constructible_from< prepared, T > == (Expected || std::same_as< T, prepared >));
      static_assert( requires( connection& c, T&& t ) { c.deallocate( std::forward< T >( t ) ); } == (Expected || std::same_as< T, prepared > || std::same_as< T, std::string_view >));
      static_assert( requires( connection& c, T&& t ) { c.prepare( "lookup", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.password( std::forward< T >( t ), "user" ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.password( "password", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.password( "password", "user", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const result& r, T&& t ) { r.index( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const row& r, T&& t ) { r.index( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const row& r, T&& t ) { r.at( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const row& r, T&& t ) { r[ std::forward< T >( t ) ]; } == Expected );
   }

   struct implicit_text
   {
      operator const char*() const;
   };

   static_assert( !text_type< int > );
   static_assert( !text_type< std::size_t > );
   static_assert( requires( const row& r ) {
      { r.at( 0 ) } -> std::same_as< field >;
      { r[ 0 ] } noexcept -> std::same_as< field >;
   } );
}  // namespace

auto main() -> int
{
   check_text_type< std::string, true >();
   check_text_type< const std::string&, true >();
   check_text_type< char*, true >();
   check_text_type< const char*, true >();
   check_text_type< char ( & )[ 32 ], true >();
   check_text_type< decltype( "text" ), true >();
   check_text_type< std::nullptr_t, false >();
   check_text_type< std::string_view, false >();
   check_text_type< tao::pq::prepared, false >();
   check_text_type< implicit_text, false >();
   check_text_type< volatile char*, false >();
   check_text_type< const char ( & )[], false >();
   return 0;
}
