// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/task.hpp>

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <coroutine>
#include <memory>
#include <optional>
#include <utility>

#include <tao/pq/nonblocking_copy.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/query_stream.hpp>

namespace
{
   using namespace tao::pq;
   using internal::expect;

   template< typename T >
   concept valid_result = requires { typename task< T >; };

   template< typename A >
   concept accepted = requires( task< void >::promise_type& promise, A&& op ) {
      promise.await_transform( std::forward< A >( op ) );
   };

   struct unrelated
   {
      auto poll() -> bool;
      auto interest() const -> socket_interest;
   };

   static_assert( internal::valid_attempt< task< int > > );
   static_assert( internal::valid_attempt< task< void > > );
   static_assert( !valid_result< int& > && !valid_result< int&& > );
   static_assert( !valid_result< std::nullopt_t > && !valid_result< std::in_place_t > );
   static_assert( !valid_result< int[ 2 ] > && !valid_result< const void > );

   static_assert( accepted< query_attempt > && accepted< task< int > > );
   static_assert( !accepted< query_attempt& > && !accepted< const query_attempt > );
   static_assert( !accepted< task< int >& > && !accepted< const task< int > > );
   static_assert( !accepted< query_stream > && !accepted< nonblocking_table_reader > && !accepted< nonblocking_table_writer > );
   static_assert( !accepted< unrelated > && !accepted< std::suspend_always > );

   void inactive( auto& op )
   {
      expect( [ & ] { return op.poll(); } );
      expect( [ & ] { return op.interest(); } );
   }

   auto increment( int& i, std::shared_ptr< int > owner ) -> task< void >
   {
      i += *owner;
      co_return;
   }

   auto negative() -> task< bool >
   {
      co_return false;
   }

   auto absent() -> task< std::optional< int > >
   {
      co_return std::nullopt;
   }

   struct alignas( __STDCPP_DEFAULT_NEW_ALIGNMENT__ ) value
   {
      int n;

      explicit value( const int i ) noexcept
         : n( i )
      {}

      value( const value& ) = delete;
      value( value&& ) noexcept = default;
      void operator=( const value& ) = delete;
      void operator=( value&& ) = delete;
      ~value() = default;
   };

   struct alignas( 2 * __STDCPP_DEFAULT_NEW_ALIGNMENT__ ) over_aligned
   {};

   static_assert( valid_result< value > );
   static_assert( !valid_result< over_aligned > );
   static_assert( valid_result< std::unique_ptr< over_aligned > > );

   auto answer() -> task< value >
   {
      co_return value( 42 );
   }

   auto compose( int& i ) -> task< int >
   {
      co_await increment( i, std::make_shared< int >( 1 ) );
      auto child = answer();
      const auto result = co_await std::move( child );
      inactive( child );
      const auto flag = co_await negative();
      const auto missing = co_await absent();
      static_assert( std::same_as< decltype( missing ), const std::optional< int > > );
      TEST_ASSERT( !flag && !missing );
      co_return result.n;
   }

   void check_lifetime()
   {
      int i = 0;
      auto owner = std::make_shared< int >( 1 );
      const std::weak_ptr< int > weak = owner;
      auto first = increment( i, std::move( owner ) );
      expect( [ & ] { return first.interest(); } );
      auto second = std::move( first );
      inactive( first );
      TEST_ASSERT( !weak.expired() && ( i == 0 ) );
      second = increment( i, std::make_shared< int >( 2 ) );
      TEST_ASSERT( weak.expired() && ( i == 0 ) );
      TEST_ASSERT( second.poll() && ( i == 2 ) );
      inactive( second );

      auto op = compose( i );
      TEST_ASSERT( ( op.poll() == 42 ) && ( i == 3 ) );
      inactive( op );
      TEST_ASSERT( negative().poll() == false );
      const auto missing = absent().poll();
      TEST_ASSERT( missing && !*missing );
   }

   struct failure
   {};

   auto fail( std::shared_ptr< int > ) -> task< int >
   {
      throw failure();
      co_return 0;
   }

   auto recover() -> task< int >
   {
      try {
         co_return co_await fail( nullptr );
      }
      catch( const failure& ) {
         co_return 42;
      }
   }

   struct throwing_move
   {
      explicit throwing_move( int ) noexcept {}
      throwing_move( const throwing_move& ) = delete;
      throwing_move( throwing_move&& ) noexcept( false )  // NOLINT(bugprone-exception-escape)
      {
         throw failure();
      }
      void operator=( const throwing_move& ) = delete;
      void operator=( throwing_move&& ) = delete;
      ~throwing_move() = default;
   };

   auto fail_extraction() -> task< throwing_move >
   {
      // Construct in the promise. Only extraction moves the value.
      co_return 42;
   }

   auto reenter( task< void >*& self ) -> task< void >
   {
      inactive( *self );
      co_return;
   }

   void run()
   {
      check_lifetime();
      auto owner = std::make_shared< int >( 0 );
      const std::weak_ptr< int > weak = owner;
      auto op = fail( std::move( owner ) );
      expect< failure >( [ & ] { return op.poll(); } );
      TEST_ASSERT( weak.expired() );
      inactive( op );
      TEST_ASSERT( recover().poll() == 42 );

      auto throwing = fail_extraction();
      expect< failure >( [ & ] { return throwing.poll(); } );
      inactive( throwing );

      task< void >* self = nullptr;
      auto recursive = reenter( self );
      self = &recursive;
      TEST_ASSERT( recursive.poll() );
      inactive( recursive );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
