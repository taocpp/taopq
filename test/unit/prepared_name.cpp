// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/statement_type.hpp>

#include <tao/pq/prepared.hpp>

#include "utils/macros.hpp"

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <tao/pq.hpp>

namespace
{
   using tao::pq::prepared;
   using tao::pq::prepared_literal;
   using namespace tao::pq::literals;

   template< typename T, typename S, bool Expected >
   consteval void check_copy_statement()
   {
      using parent = const std::shared_ptr< tao::pq::transaction >&;
      static_assert( std::constructible_from< T, parent, S > == Expected );
      static_assert( requires( parent tr, S&& s ) { T::start( tr, std::forward< S >( s ) ); } == Expected );
      static_assert( !std::constructible_from< T, parent, S, int > );
      static_assert( !std::constructible_from< T, parent, S, tao::pq::parameter& > );
      static_assert( !requires( parent tr, S&& s ) { T::start( tr, std::forward< S >( s ), 42 ); } );
      static_assert( !requires( parent tr, S&& s, tao::pq::parameter& p ) { T::start( tr, std::forward< S >( s ), p ); } );
   }

   template< typename S, bool Expected >
   consteval auto check_statement_type() -> bool
   {
      using namespace tao::pq;
      static_assert( statement_type< S > == Expected );
      static_assert( requires( connection& c, S&& s ) { c.describe( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( connection& c, S&& s ) { c.deallocate( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( connection& c, S&& s ) { c.describe_start( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( connection& c, S&& s ) { c.deallocate_start( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( connection& c, S&& s ) { c.execute( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( connection& c, S&& s ) { c.execute_start( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( connection& c, S&& s ) { c.stream_start( { .rows_per_chunk = 2 }, std::forward< S >( s ) ); } == Expected );
      static_assert( requires( connection_pool& pool, S&& s ) { pool.execute( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( transaction& tr, S&& s ) { tr.execute( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( transaction& tr, S&& s ) { tr.execute_start( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( transaction& tr, S&& s ) { tr.stream_start( { .rows_per_chunk = 2 }, std::forward< S >( s ) ); } == Expected );
      static_assert( requires( transaction& tr, S&& s ) { tr.send( std::forward< S >( s ) ); } == Expected );
      static_assert( requires( pipeline& pl, S&& s ) { pl.send( std::forward< S >( s ) ); } == Expected );
      check_copy_statement< table_reader, S, Expected >();
      check_copy_statement< table_writer, S, Expected >();
      return true;
   }

   struct implicit_sql
   {
      operator const char*() const;
   };

   struct implicit_view
   {
      operator std::string_view() const;
   };

   struct implicit_identifier
   {
      operator prepared() const;
   };

   static_assert( std::copyable< prepared > );
   static_assert( std::same_as< decltype( "find_user"_prepared ), prepared_literal > );
   static_assert( std::is_trivially_copyable_v< prepared_literal > );
   static_assert( std::constructible_from< prepared, prepared_literal > );
   static_assert( !std::convertible_to< prepared_literal, prepared > );
   static_assert( !std::convertible_to< prepared_literal, const prepared& > );
   static_assert( !std::constructible_from< prepared_literal, std::string_view > );
   static_assert( !tao::pq::text_type< prepared_literal > );
   static_assert( check_statement_type< prepared_literal, true >() );
   static_assert( check_statement_type< const prepared_literal&, true >() );
   static_assert( check_statement_type< volatile prepared_literal&, false >() );
   static_assert( "_Case42"_prepared.name() == "_Case42" );

   // Require constant evaluation so invalid names fail substitution.
   template< const auto& Name, std::size_t Size = sizeof( Name ) - 1 >
   concept valid_literal = requires {
      // MSVC 19.44 fails to find the unqualified literal operator in this requirement (C2607).
      typename std::integral_constant< std::size_t, tao::pq::literals::operator""_prepared( Name, Size ).name().size() >;
   };

   constexpr char valid[] = "lookup";
   constexpr char empty[] = "";
   constexpr char leading_digit[] = "42";
   constexpr char space[] = " ";
   constexpr char embedded_nul[] = "bad\0name";
   static_assert( valid_literal< valid > );
   static_assert( !valid_literal< valid, 3 > );
   static_assert( !valid_literal< empty > );
   static_assert( valid_literal< leading_digit > );
   static_assert( valid_literal< space > );
   static_assert( !valid_literal< embedded_nul > );
   static_assert( !std::convertible_to< std::string, prepared > );
   static_assert( !std::convertible_to< const char*, prepared > );
   static_assert( !std::convertible_to< prepared, std::string > );
   static_assert( !std::convertible_to< prepared, const char* > );
   static_assert( check_statement_type< prepared, true >() );
   static_assert( check_statement_type< prepared&, true >() );
   static_assert( check_statement_type< const prepared&, true >() );
   static_assert( check_statement_type< volatile prepared&, false >() );
   static_assert( check_statement_type< const volatile prepared&, false >() );
   static_assert( check_statement_type< std::string, true >() );
   static_assert( check_statement_type< const std::string&, true >() );
   static_assert( check_statement_type< char*, true >() );
   static_assert( check_statement_type< const char*, true >() );
   static_assert( check_statement_type< char ( & )[ 32 ], true >() );
   static_assert( check_statement_type< decltype( "SELECT 1" ), true >() );
   static_assert( check_statement_type< std::nullptr_t, false >() );
   static_assert( check_statement_type< std::string_view, true >() );
   static_assert( check_statement_type< std::string_view&, true >() );
   static_assert( check_statement_type< const std::string_view&, true >() );
   static_assert( check_statement_type< implicit_sql, false >() );
   static_assert( check_statement_type< implicit_view, false >() );
   static_assert( check_statement_type< implicit_identifier, false >() );
   static_assert( check_statement_type< std::reference_wrapper< prepared >, false >() );
   static_assert( check_statement_type< std::reference_wrapper< const prepared_literal >, false >() );
   static_assert( check_statement_type< volatile char*, false >() );
   static_assert( check_statement_type< const char ( & )[], false >() );
   static_assert( check_statement_type< tao::pq::internal::statement, false >() );

   void check_invalid( const auto& make_name, const std::string_view expected )
   {
      try {
         std::ignore = make_name();
         TEST_FAILED;
      }
      catch( const std::invalid_argument& e ) {
         TEST_ASSERT( e.what() == expected );
      }
   }
}  // namespace

auto main() -> int
{
   std::string name = "lookup_record_by_identifier";
   const prepared original( name );
   name.clear();
   auto copy = original;
   const auto moved = std::move( copy );
   TEST_ASSERT( moved.name() == original.name() );
   TEST_ASSERT( original.name() == "lookup_record_by_identifier" );
   TEST_ASSERT( prepared( std::string( "temporary" ) ).name() == "temporary" );
   constexpr auto literal = "lookup_record_by_identifier"_prepared;
   const tao::pq::internal::checked_statement checked( literal );
   TEST_ASSERT( checked.get().is_prepared );
   TEST_ASSERT( checked.get().value == literal.name().data() );
   const prepared owned( literal );
   TEST_ASSERT( owned.name() == literal.name() );
   name = "lookup_suffix";
   const prepared from_view( std::string_view( name ).substr( 0, 6 ) );
   name.clear();
   TEST_ASSERT( from_view.name() == "lookup" );
   TEST_ASSERT( prepared( leading_digit ).name() == leading_digit );
   TEST_ASSERT( prepared( space ).name() == space );
   TEST_ASSERT( prepared( "line\nbreak" ).name() == "line\nbreak" );
   check_invalid( [] { return prepared( std::string_view{} ); }, "empty prepared statement name" );
   check_invalid( [] { return prepared( "" ); }, "empty prepared statement name" );
   check_invalid( [] { return prepared( embedded_nul ); }, "embedded NUL in text" );
   constexpr std::string_view embedded( embedded_nul, sizeof( embedded_nul ) - 1 );
   check_invalid( [ & ] { return prepared( embedded ); }, "embedded NUL in text" );
   name = embedded;
   check_invalid( [ & ] { return prepared( std::move( name ) ); }, "embedded NUL in text" );
   TEST_ASSERT( name == embedded );
   const char* missing = nullptr;
   check_invalid( [ & ] { return prepared( missing ); }, "null text pointer" );
   const char padded[ 16 ] = "lookup";
   check_invalid( [ & ] { return prepared( padded ); }, "embedded NUL in text" );
   char unterminated[] = { 'a', 'b' };
   check_invalid( [ & ] { return prepared( unterminated ); }, "unterminated text buffer" );
   char buffer[ 16 ] = "lookup";
   const prepared id( buffer );
   buffer[ 0 ] = 'x';
   TEST_ASSERT( id.name() == "lookup" );
   return 0;
}
