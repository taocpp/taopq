// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/task.hpp>

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"
#include "utils/task.hpp"

#include <array>
#include <concepts>
#include <coroutine>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <tao/pq/is_aggregate.hpp>
#include <tao/pq/nonblocking_copy.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/query_stream.hpp>
#include <tao/pq/result.hpp>
#include <tao/pq/result_traits.hpp>
#include <tao/pq/row.hpp>
#include <tao/pq/table_row.hpp>

namespace example
{
   template< typename Name >
   struct person
   {
      int id;
      Name name;
   };

}  // namespace example

template< typename Name >
inline constexpr bool tao::pq::is_aggregate_result< example::person< Name > > = true;

namespace
{
   using namespace tao::pq;
   using internal::expect;

   template< typename T >
   concept valid_result = requires { typename task< T >; };

   template< typename T, typename U >
   concept returnable = requires( typename task< T >::promise_type& promise, U&& arg ) {
      promise.return_value( std::forward< U >( arg ) );
   };

   template< typename A >
   concept accepted = requires( task< void >::promise_type& promise, A&& op ) {
      promise.await_transform( std::forward< A >( op ) );
   };

   template< typename T, typename... Args >
   concept pollable = requires( T&& op, Args&&... args ) {
      std::forward< T >( op ).poll( std::forward< Args >( args )... );
   };

   template< typename T >
   concept step_value = requires( task_step< T >& step ) { step.value(); };

   template< typename Result, typename Handle, typename Op >
   constexpr auto borrowed_step( Op ( Handle::* )() & noexcept ) -> bool
   {
      static_assert( !pollable< Op& > && !valid_result< Op > && !accepted< Op& > );
      return requires( task< void >::promise_type& promise, Op&& op ) {
         { promise.await_transform( std::move( op ) ).await_resume() } -> std::same_as< Result >;
      };
   }

   struct incomplete;

   struct unrelated
   {
      auto poll() -> bool;
      auto interest() const -> socket_interest;
   };

   template< typename T >
   struct label
   {
      T text;

      static auto from_taopq( T text ) -> label
      {
         return { std::move( text ) };
      }
   };

   static_assert( internal::valid_attempt< task< int > > );
   static_assert( internal::valid_attempt< task< void > > );
   static_assert( requires( task< int >& op, task< void >& done ) {
      { op.poll() } -> std::same_as< std::optional< int > >;
      { op.poll( stop_on_yield ) } -> std::same_as< task_step< int > >;
      { done.poll() } -> std::same_as< bool >;
      { done.poll( stop_on_yield ) } -> std::same_as< task_step< void > >;
   } );
   static_assert( !pollable< const task< int >&, stop_on_yield_t > && !pollable< task< int >, stop_on_yield_t > );
   static_assert( !pollable< task< int >&, bool > && !pollable< task< int >&, decltype( yield() ) > );
   static_assert( !pollable< query_attempt&, stop_on_yield_t > );
   static_assert( step_value< int > && !step_value< void > );
   static_assert( requires( task_step< int >& step ) {
      { step.value() } -> std::same_as< int& >;
      { std::as_const( step ).value() } -> std::same_as< const int& >;
      { std::move( step ).value() } -> std::same_as< int&& >;
   } );
   static_assert( accepted< decltype( yield() ) > );

   static_assert( !valid_result< incomplete > );
   static_assert( !valid_result< int& > && !valid_result< int&& > );
   static_assert( !valid_result< std::nullopt_t > && !valid_result< std::in_place_t > );
   static_assert( !valid_result< int[ 2 ] > && !valid_result< const void > );

   static_assert( valid_result< result > );
   static_assert( !valid_result< row > && !valid_result< field > );
   static_assert( !valid_result< const row > && !valid_result< const field > );
   static_assert( !valid_result< table_row > && !valid_result< table_field > );
   static_assert( !valid_result< const table_row > && !valid_result< const table_field > );
   static_assert( valid_result< std::string > && !valid_result< std::string_view > );
   static_assert( !valid_result< const std::string_view > && !valid_result< const char* > );
   static_assert( valid_result< std::tuple< int, std::string > > );
   static_assert( !valid_result< std::tuple< int, std::string_view > > );
   static_assert( !valid_result< std::optional< std::pair< int, std::string_view > > > );
   static_assert( valid_result< label< std::string > > && !valid_result< label< std::string_view > > );

   using owned_person = example::person< std::string >;
   using borrowed_person = example::person< std::string_view >;
   static_assert( result_type< owned_person > && valid_result< owned_person > );
   static_assert( result_type< borrowed_person > && !valid_result< borrowed_person > );

   static_assert( valid_result< std::vector< std::string > > );
   static_assert( !valid_result< std::vector< std::string_view > > );
   static_assert( !valid_result< const std::vector< std::tuple< int, std::string_view > > > );
   static_assert( valid_result< std::map< int, std::string > > );
   static_assert( !valid_result< std::map< int, std::string_view > > );
   static_assert( !valid_result< std::map< std::string_view, int > > );
   // A value_type alone does not make a type an as_container() target.
   static_assert( valid_result< std::array< std::string_view, 2 > > );

   static_assert( accepted< query_attempt > && accepted< task< int > > );
   static_assert( !accepted< query_attempt& > && !accepted< const query_attempt > );
   static_assert( !accepted< task< int >& > && !accepted< const task< int > > );
   static_assert( !accepted< nonblocking_table_reader > && !accepted< nonblocking_table_writer > );
   static_assert( !accepted< unrelated > && !accepted< std::suspend_always > );

   static_assert( !accepted< query_stream > && !accepted< query_stream& > );

   template< typename Stream, typename Reader, typename Writer >
   consteval auto check_borrowed_steps() -> bool
   {
      // An unprefixed call could silently discard the operation instead of performing it.
      static_assert( !requires( Stream& s ) { s.next(); } );
      static_assert( !requires( Reader& r ) { r.ready(); } );
      static_assert( !requires( Reader& r ) { r.get_row(); } );
      static_assert( !requires( Reader& r ) { r.get_raw_data(); } );
      static_assert( !requires( Reader& r ) { r.drain(); } );
      static_assert( !requires( Writer& w ) { w.ready(); } );
      static_assert( !requires( Writer& w ) { w.commit(); } );
      static_assert( !requires( Writer& w ) { w.abort(); } );

      static_assert( borrowed_step< result >( &Stream::co_next ) );
      static_assert( borrowed_step< void >( &Reader::co_ready ) );
      static_assert( borrowed_step< bool >( &Reader::co_get_row ) );
      static_assert( borrowed_step< std::string_view >( &Reader::co_get_raw_data ) );
      static_assert( borrowed_step< void >( &Reader::co_drain ) );
      static_assert( borrowed_step< void >( &Writer::co_ready ) );
      static_assert( borrowed_step< std::size_t >( &Writer::co_commit ) );
      static_assert( borrowed_step< void >( &Writer::co_abort ) );
      return true;
   }

   static_assert( check_borrowed_steps< query_stream, nonblocking_table_reader, nonblocking_table_writer >() );

   void inactive( auto& op )
   {
      expect( [ & ] { return op.poll(); } );
      expect( [ & ] { return op.poll( stop_on_yield ); } );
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
      explicit value( value&& ) noexcept = default;
      void operator=( const value& ) = delete;
      void operator=( value&& ) = delete;
      ~value() = default;
   };

   struct alignas( 2 * __STDCPP_DEFAULT_NEW_ALIGNMENT__ ) over_aligned
   {};

   static_assert( valid_result< value > );
   static_assert( !valid_result< over_aligned > );
   static_assert( valid_result< std::unique_ptr< over_aligned > > );

   static_assert( returnable< value, value > && !returnable< value, int > );
   static_assert( !returnable< value, value& > );
   static_assert( returnable< bool, bool > && !returnable< bool, std::optional< bool > > );
   static_assert( returnable< std::optional< bool >, bool > );
   static_assert( returnable< std::string, const char* > && !returnable< std::string, std::string_view > );
   static_assert( !returnable< std::vector< int >, int > );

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
      auto flag = negative();
      TEST_ASSERT( flag.poll() == false );
      auto empty = absent();
      const auto missing = empty.poll();
      TEST_ASSERT( missing && !*missing );
   }

   struct failure
   {};

   auto pause_twice( int& phase ) -> task< void >
   {
      ++phase;
      co_await yield();
      ++phase;
      co_await yield();
      ++phase;
   }

   auto after_pauses( task< void > child ) -> task< value >
   {
      co_await std::move( child );
      co_return value( 42 );
   }

   auto fail_after_yield( std::shared_ptr< int > ) -> task< int >
   {
      co_await yield();
      throw failure();
   }

   auto value_after_yield( const int moves ) -> task< internal::task_value >
   {
      co_await yield();
      co_return moves;
   }

   void check_steps()
   {
      int phase = 0;
      auto op = after_pauses( pause_twice( phase ) );
      const auto first = op.poll( stop_on_yield );
      static_assert( std::same_as< decltype( first ), const task_step< value > > );
      TEST_ASSERT( first.yielded() && !first.completed() && !first.waiting() && ( phase == 1 ) );
      expect< std::bad_optional_access >( [ & ] { return first.value().n; } );
      expect( [ & ] { return op.interest(); } );
      auto moved = std::move( op );
      inactive( op );
      TEST_ASSERT( moved.poll( stop_on_yield ).yielded() && ( phase == 2 ) );
      auto last = moved.poll( stop_on_yield );
      TEST_ASSERT( last.completed() && !last.yielded() && !last.waiting() && ( phase == 3 ) );
      const value result( std::move( last ).value() );
      TEST_ASSERT( result.n == 42 );
      inactive( moved );

      // The ordinary driver consumes all yields, including nested ones.
      phase = 0;
      auto legacy = after_pauses( pause_twice( phase ) );
      const auto answer = legacy.poll();
      TEST_ASSERT( answer && ( answer->n == 42 ) && ( phase == 3 ) );
      auto mixed = pause_twice( phase );
      TEST_ASSERT( mixed.poll( stop_on_yield ).yielded() && mixed.poll() && ( phase == 6 ) );
      auto done = increment( phase, std::make_shared< int >( 1 ) );
      TEST_ASSERT( done.poll( stop_on_yield ).completed() && ( phase == 7 ) );

      auto flag = negative();
      const auto no = flag.poll( stop_on_yield );
      TEST_ASSERT( no.completed() && !no.value() );
      auto empty = absent();
      const auto missing = empty.poll( stop_on_yield );
      TEST_ASSERT( missing.completed() && !missing.value() );
      auto throwing = internal::make_value( 0 );
      expect< internal::move_failure >( [ & ] { return throwing.poll( stop_on_yield ); } );
      inactive( throwing );

      // Move out of the child successfully, then fail in the suspended parent's awaiter.
      auto parent = internal::recover_extraction( value_after_yield( 1 ) );
      TEST_ASSERT( parent.poll( stop_on_yield ).yielded() );
      TEST_ASSERT( parent.poll() == true );
      inactive( parent );

      auto owner = std::make_shared< int >( 0 );
      const std::weak_ptr< int > weak = owner;
      auto failed = fail_after_yield( std::move( owner ) );
      TEST_ASSERT( failed.poll( stop_on_yield ).yielded() && !weak.expired() );
      expect< failure >( [ & ] { return failed.poll( stop_on_yield ); } );
      TEST_ASSERT( weak.expired() );
      inactive( failed );
   }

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

   auto reenter( task< void >*& self ) -> task< void >
   {
      inactive( *self );
      co_return;
   }

   void run()
   {
      check_lifetime();
      check_steps();
      auto owner = std::make_shared< int >( 0 );
      const std::weak_ptr< int > weak = owner;
      auto op = fail( std::move( owner ) );
      expect< failure >( [ & ] { return op.poll(); } );
      TEST_ASSERT( weak.expired() );
      inactive( op );
      auto recovered = recover();
      TEST_ASSERT( recovered.poll() == 42 );

      auto throwing = internal::make_value( 0 );
      expect< internal::move_failure >( [ & ] { return throwing.poll(); } );
      inactive( throwing );

      // Fail in the child poll, parent awaiter storage and await_resume().
      for( int moves = 0; moves < 3; ++moves ) {
         auto parent = internal::recover_extraction( internal::make_value( moves ) );
         TEST_ASSERT( parent.poll() == true );
      }
      auto success = internal::recover_extraction( internal::make_value( 10 ) );
      TEST_ASSERT( success.poll() == false );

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
