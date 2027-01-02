// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/text_type.hpp>

#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <concepts>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include <tao/pq.hpp>
#include <tao/pq/internal/identifier.hpp>

namespace
{
   using namespace tao::pq;

   template< typename... Ts >
   concept quotable = requires( const connection& c, Ts&&... ts ) {
      { c.quote_identifier( std::forward< Ts >( ts )... ) } -> std::same_as< std::string >;
   };

   static_assert( !quotable<> );

   template< typename T, bool Expected >
   consteval void check_text_type()
   {
      static_assert( text_type< T > == Expected );
      static_assert( std::constructible_from< exact_name, T > == Expected );
      static_assert( requires( T&& t ) { connection::create( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( T&& t ) { connection::create( std::forward< T >( t ), std::chrono::steady_clock::now() ); } == Expected );
      static_assert( requires( T&& t ) { connection::connect_start( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( T&& t ) { connection_pool::create( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const std::shared_ptr< transaction >& tr, T&& t ) { large_object::import_file( tr, std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const std::shared_ptr< transaction >& tr, T&& t ) { large_object::export_file( tr, oid::invalid, std::forward< T >( t ) ); } == Expected );
      static_assert( std::constructible_from< connection_parameters::entry, T, std::string > == Expected );
      static_assert( std::constructible_from< connection_parameters::entry, std::string, T > == Expected );
      static_assert( requires( connection_parameters& p, T&& t ) { p.add( std::forward< T >( t ), "value" ); } == Expected );
      static_assert( requires( connection_parameters& p, T&& t ) { p.add( "key", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const connection& c, T&& t ) { c.parameter_status( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const connection& c, T&& t ) { c.ssl_attribute( std::forward< T >( t ) ); } == Expected );
      static_assert( quotable< T > == Expected );
      static_assert( quotable< std::string_view, T > == Expected );
      static_assert( requires( connection& c, T&& t ) { c.prepare( std::forward< T >( t ), "SELECT 1" ); } == Expected );
      constexpr bool accepts_name = Expected || std::same_as< T, prepared > || std::same_as< T, prepared_literal >;
      static_assert( std::constructible_from< prepared, T > == accepts_name );
      static_assert( requires( connection& c, T&& t ) { c.prepare( "lookup", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.password( std::forward< T >( t ), "user" ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.password( "password", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.password( "password", "user", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.listen( std::forward< T >( t ) ); } == Expected );
      static_assert( !requires( connection& c, T&& t ) { c.listen( std::forward< T >( t ), {} ); } );
      static_assert( requires( connection& c, T&& t ) { c.unlisten( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.notify( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.notify( std::forward< T >( t ), "payload" ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.notify( "events", std::forward< T >( t ) ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.set_notification_handler( std::forward< T >( t ), {} ); } == Expected );
      static_assert( requires( connection& c, T&& t ) { c.set_notification_handler( std::forward< T >( t ), c.notification_handler() ); } == Expected );
      static_assert( requires( const connection& c, T&& t ) { { c.notification_handler( std::forward< T >( t ) ) } noexcept; } == Expected );
      static_assert( requires( connection& c, T&& t ) { { c.reset_notification_handler( std::forward< T >( t ) ) } noexcept; } == Expected );
      static_assert( requires( const result& r, T&& t ) { r.find_column( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const result& r, T&& t ) { r.index( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const row& r, T&& t ) { r.find_column( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const row& r, T&& t ) { r.index( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const row& r, T&& t ) { r.at( std::forward< T >( t ) ); } == Expected );
      static_assert( requires( const row& r, T&& t ) { r[ std::forward< T >( t ) ]; } == Expected );
   }

   struct implicit_text
   {
      operator const char*() const;
   };

   struct implicit_view
   {
      operator std::string_view() const;
   };

   static_assert( !text_type< int > );
   static_assert( !text_type< std::size_t > );
   static_assert( !text_type< exact_name > );
   static_assert( !std::convertible_to< std::string, exact_name > );
   static_assert( requires( const row& r ) {
      { r.at( 0 ) } -> std::same_as< field >;
      { r[ 0 ] } noexcept -> std::same_as< field >;
   } );

   void check_storage()
   {
      char buffer[] = "abc\0unused";
      const auto text = internal::checked_text_view( buffer );
      TEST_ASSERT( text.data() == buffer && text == "abc" );
      const auto parameter = internal::check_text_parameter( buffer );
      TEST_ASSERT( parameter.data == buffer && parameter.size == 3 );
      buffer[ 0 ] = '\0';
      TEST_ASSERT( internal::checked_text_view( buffer ).empty() );
      TEST_ASSERT( internal::check_text_parameter( buffer ).size == 0 );
      TEST_THROWS( internal::checked_text_view( "abc\0unused" ) );

      static_assert( internal::checked_identifier( "a.b" ) == "a.b" );
      const auto limit = std::string( 61, 'x' ) + "\xc3\xa9";
      TEST_ASSERT( internal::checked_identifier( limit ).data() == limit.data() );
      const auto longer = limit + "x";
      TEST_THROWS( internal::checked_identifier( longer ) );
      TEST_THROWS( internal::checked_identifier( "" ) );

      const std::string_view empty;
      TEST_ASSERT( internal::checked_text( empty ).empty() );
      char data[] = { 'a', 'b', 'c' };
      const std::string_view view( data, sizeof( data ) );
      const internal::checked_statement owned( view );
      data[ 0 ] = 'x';
      TEST_ASSERT( !owned.get().is_prepared );
      TEST_ASSERT( std::string_view( owned.get().value ) == "abc" );

      const std::string sql = "SELECT 42";
      const internal::checked_statement borrowed( sql );
      TEST_ASSERT( !borrowed.get().is_prepared );
      TEST_ASSERT( borrowed.get().value == sql.c_str() );

      const prepared id( "lookup" );
      const internal::checked_statement named( id );
      TEST_ASSERT( named.get().is_prepared );
      TEST_ASSERT( named.get().value == id.name().c_str() );
   }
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
   check_text_type< std::string_view, true >();
   check_text_type< std::string_view&, true >();
   check_text_type< const std::string_view&, true >();
   check_text_type< tao::pq::prepared, false >();
   check_text_type< tao::pq::prepared_literal, false >();
   check_text_type< implicit_text, false >();
   check_text_type< implicit_view, false >();
   check_text_type< volatile char*, false >();
   check_text_type< const char ( & )[], false >();
   return tao::pq::internal::run_test( check_storage );
}
