// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/poll.hpp>

#include <chrono>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq/binary.hpp>
#include <tao/pq/cancel_attempt.hpp>
#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/connection_pool_attempt.hpp>
#include <tao/pq/nonblocking_copy.hpp>
#include <tao/pq/poll.hpp>
#include <tao/pq/prepared_attempt.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/query_stream.hpp>
#include <tao/pq/socket_interest.hpp>
#include <tao/pq/table_reader.hpp>
#include <tao/pq/table_writer.hpp>
#include <tao/pq/task.hpp>
#include <tao/pq/transaction_attempt.hpp>

namespace
{
   using namespace std::chrono_literals;
   using std::chrono::milliseconds;
   using std::chrono::steady_clock;
   using tao::pq::internal::remaining_poll_interval;
   using tao::pq::internal::timeout_deadline;

   template< typename T >
   concept lvalue_poll = requires( T& op ) { op.poll(); } && !requires( T& op ) { std::move( op ).poll(); };

   static_assert( lvalue_poll< tao::pq::cancel_attempt > );
   static_assert( lvalue_poll< tao::pq::connection_attempt > );
   static_assert( lvalue_poll< tao::pq::connection_pool_attempt > );
   static_assert( lvalue_poll< tao::pq::deallocate_attempt > );
   static_assert( lvalue_poll< tao::pq::describe_attempt > );
   static_assert( lvalue_poll< tao::pq::prepare_attempt > );
   static_assert( lvalue_poll< tao::pq::query_attempt > );
   static_assert( lvalue_poll< tao::pq::transaction_attempt > );
   static_assert( lvalue_poll< tao::pq::transaction_finish_attempt > );
   static_assert( lvalue_poll< tao::pq::nonblocking_table_reader > );
   static_assert( lvalue_poll< tao::pq::nonblocking_table_writer > );
   static_assert( lvalue_poll< tao::pq::task< int > > );
   static_assert( lvalue_poll< tao::pq::task< void > > );

   template< typename T >
   concept can_poll_next = requires( T&& stream ) { std::forward< T >( stream ).poll_next(); };

   static_assert( can_poll_next< tao::pq::query_stream& > && !can_poll_next< tao::pq::query_stream > );

   template< typename Reader, typename Writer, typename BlockingReader, bool Expected >
   consteval auto check_copy_steps() -> bool
   {
      static_assert( requires { std::declval< Reader >().try_get_row(); } == Expected );
      static_assert( requires { std::declval< Reader >().try_get_raw_data(); } == Expected );
      static_assert( requires { std::declval< Reader >().parse_row(); } == Expected );
      static_assert( requires { std::declval< Reader >().try_drain(); } == Expected );
      static_assert( requires { std::declval< Writer >().try_commit(); } == Expected );
      static_assert( requires { std::declval< Writer >().try_abort(); } == Expected );
      static_assert( requires { std::declval< BlockingReader >().get_row(); } == Expected );
      static_assert( requires { std::declval< BlockingReader >().parse_row(); } == Expected );
      return true;
   }

   using reader = tao::pq::nonblocking_table_reader;
   using writer = tao::pq::nonblocking_table_writer;
   using tao::pq::table_reader;
   using tao::pq::table_writer;
   static_assert( check_copy_steps< reader&, writer&, table_reader&, true >() );
   static_assert( check_copy_steps< reader&&, writer&&, table_reader&&, false >() );
   static_assert( check_copy_steps< const reader&, const writer&, const table_reader&, false >() );

   template< typename T >
   concept can_insert = requires( T&& w ) { std::forward< T >( w ).insert( 42 ); };

   template< typename T, typename Data >
   concept can_insert_raw = requires( T&& w, Data data ) { std::forward< T >( w ).insert_raw( data ); };

   static_assert( can_insert< writer& > && !can_insert< writer > );
   static_assert( can_insert_raw< writer&, const char* > && !can_insert_raw< writer, const char* > );
   static_assert( can_insert_raw< writer&, tao::pq::binary_view > && !can_insert_raw< writer, tao::pq::binary_view > );

   static_assert( can_insert< table_writer& > && !can_insert< table_writer > );
   static_assert( can_insert_raw< table_writer&, const char* > && !can_insert_raw< table_writer, const char* > );
   static_assert( can_insert_raw< table_writer&, tao::pq::binary_view > && !can_insert_raw< table_writer, tao::pq::binary_view > );

   // Synchronous operations that finish the transfer still accept temporaries.
   static_assert( requires( table_reader&& r, table_writer&& w ) {
      std::move( r ).as_container< std::vector< int > >();
      std::move( r ).drain();
      std::move( r ).cancel();
      std::move( w ).commit();
      std::move( w ).abort();
   } );

   static_assert( std::is_same_v< tao::pq::poll::callback, tao::pq::poll::status( tao::pq::socket_interest, std::optional< milliseconds > ) > );

   constexpr steady_clock::time_point epoch{};
   constexpr auto first = steady_clock::time_point::min();
   constexpr auto last = steady_clock::time_point::max();
   constexpr auto tick = steady_clock::duration( 1 );
   constexpr int limit = std::numeric_limits< int >::max();

   static_assert( timeout_deadline( epoch, milliseconds::min() ) == epoch );
   static_assert( timeout_deadline( epoch, 0ms ) == epoch );
   static_assert( timeout_deadline( epoch, 1ms ) == ( epoch + 1ms ) );
   static_assert( timeout_deadline( last - 2ms, 1ms ) == ( last - 1ms ) );
   static_assert( timeout_deadline( last - 1ms, 2ms ) == last );
   static_assert( timeout_deadline( first, milliseconds::max() ) == last );

   static_assert( remaining_poll_interval( last, first ).milliseconds == 0 );
   static_assert( remaining_poll_interval( epoch, epoch ).milliseconds == 0 );
   static_assert( remaining_poll_interval( epoch, epoch + tick ).milliseconds == 1 );
   static_assert( remaining_poll_interval( epoch, epoch + 1ms + tick ).milliseconds == 2 );
   static_assert( remaining_poll_interval( last - 1ms, last ).milliseconds == 1 );
   static_assert( remaining_poll_interval( first, last ).capped );

   constexpr auto boundary = epoch + milliseconds( limit );
   static_assert( remaining_poll_interval( epoch, boundary ).milliseconds == limit );
   static_assert( !remaining_poll_interval( epoch, boundary ).capped );
   static_assert( remaining_poll_interval( epoch, boundary + tick ).milliseconds == limit );
   static_assert( remaining_poll_interval( epoch, boundary + tick ).capped );
}  // namespace

auto main() -> int
{
   return 0;
}
