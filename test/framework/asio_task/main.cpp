// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifdef TAOPQ_TEST_BOOST_ASIO
#include <tao/pq/experimental/boost_asio.hpp>
#ifdef TAOPQ_TEST_BOTH_ASIO
#include <tao/pq/experimental/asio.hpp>
#endif
#include <boost/asio.hpp>
namespace net = boost::asio;
using wait_error = boost::system::system_error;
using driver = tao::pq::internal::boost_asio_driver;
#else
#include <tao/pq/experimental/asio.hpp>
#ifdef TAOPQ_TEST_BOTH_ASIO
#include <tao/pq/experimental/boost_asio.hpp>
#endif
#include <asio.hpp>
namespace net = asio;
using wait_error = std::system_error;
using driver = tao::pq::internal::asio_driver;
#endif

#include "batch.hpp"
#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"
#include "utils/task.hpp"

#include <chrono>
#include <concepts>
#include <cstddef>
#include <exception>
#include <future>
#include <memory>
#include <memory_resource>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include <sys/socket.h>
#include <unistd.h>

#include <libpq-fe.h>

#include <tao/pq.hpp>

// Catch accidental use of the runner's system headers in the pinned builds.
#ifdef TAOPQ_TEST_ASIO_VERSION
#include <asio/version.hpp>
static_assert( ASIO_VERSION == TAOPQ_TEST_ASIO_VERSION );
#endif
#ifdef TAOPQ_TEST_BOOST_VERSION
#include <boost/version.hpp>
static_assert( BOOST_VERSION == TAOPQ_TEST_BOOST_VERSION );
#endif

namespace
{
   using namespace tao::pq;

   static_assert( net::is_async_operation< task< int > >::value );
   static_assert( !net::is_async_operation< task< int >& >::value );
   static_assert( !net::is_async_operation< const task< int > >::value );
   static_assert( !net::is_async_operation< query_attempt >::value );
   static_assert( !std::invocable< task< int >, int > );
#ifdef TAOPQ_TEST_BOTH_ASIO
   static_assert( asio::is_async_operation< task< result > >::value );
   static_assert( boost::asio::is_async_operation< task< result > >::value );
#endif

   // A plain callback must be rejected without instantiating the driver.
   using callback = void ( * )( std::exception_ptr );
   static_assert( !std::invocable< task< void >, callback > );

   struct number
   {
      int n;

      explicit number( const int i ) noexcept
         : n( i )
      {}

      explicit number( number&& ) noexcept = default;
   };

   auto make_number() -> task< number >
   {
      co_return number( 42 );
   }

   auto empty() -> task< std::optional< int > >
   {
      co_return std::nullopt;
   }

   auto mark( bool& ran, std::shared_ptr< int > = {} ) -> task< void >
   {
      ran = true;
      co_return;
   }

   auto connect( std::string info ) -> task< std::shared_ptr< connection > >
   {
      co_return co_await connection::connect_start( info );
   }

   auto receive( query_attempt op ) -> task< result >
   {
      co_return co_await std::move( op );
   }

   auto nested( connection& c ) -> task< result >
   {
      co_return co_await receive( c.execute_start( "SELECT $1::integer + $2", 19, 23 ) );
   }

   using strand_type = net::strand< net::io_context::executor_type >;

   void run_on_two_threads( net::io_context& context )
   {
      auto worker = std::async( std::launch::async, [ & ] { context.run(); } );
      context.run();
      worker.get();
   }

   void check_associations()
   {
      net::io_context context;
      const auto strand = net::make_strand( context );
      const auto immediate = net::make_strand( context );
      net::cancellation_signal signal;
      std::pmr::monotonic_buffer_resource resource;
      const std::pmr::polymorphic_allocator< int > allocator( &resource );
      auto allocated = net::bind_allocator( allocator, [] {} );
      auto ready = net::bind_immediate_executor( immediate, std::move( allocated ) );
      auto handler = net::bind_executor( strand, net::bind_cancellation_slot( signal.slot(), std::move( ready ) ) );

      bool ran = false;
      internal::asio_task_pending< void, driver, decltype( handler ) > pending{ std::move( handler ), mark( ran ), {} };
      TEST_ASSERT( net::get_associated_executor( pending ) == strand );
      TEST_ASSERT( net::get_associated_immediate_executor( pending, strand ) == immediate );
      TEST_ASSERT( net::get_associated_cancellation_slot( pending ) == signal.slot() );
      TEST_ASSERT( net::get_associated_allocator( pending ) == allocator );
   }

   auto yield_twice( const strand_type& strand, int& turns ) -> task< void >
   {
      for( int i = 1; i <= 2; ++i ) {
         net::post( strand, [ &turns ] { ++turns; } );
         co_await yield();
         TEST_ASSERT( strand.running_in_this_thread() && ( turns == i ) );
      }
   }

   auto after_yields( const strand_type& strand, int& turns ) -> task< int >
   {
      co_await yield_twice( strand, turns );
      co_return turns;
   }

   auto switch_sockets( const strand_type& strand ) -> task< void >
   {
      // Each connection needs a write wait. Keep both open so the sockets differ.
      TEST_ASSERT( strand.running_in_this_thread() );
      const auto a = co_await connect( internal::test_database() );
      TEST_ASSERT( strand.running_in_this_thread() );

      co_await yield();
      TEST_ASSERT( strand.running_in_this_thread() );

      const auto b = co_await connect( internal::test_database() );
      TEST_ASSERT( strand.running_in_this_thread() );
      TEST_ASSERT( a->socket() != b->socket() );
      TEST_ASSERT( a->is_idle() && b->is_idle() );
   }

   auto sum_rows( connection& c ) -> task< int >
   {
      auto reader = table_reader::start(
         c.direct(), "COPY (SELECT generate_series(1, 512)) TO STDOUT" );
      co_await reader.co_ready();

      int rows = 0;
      int total = 0;
      while( co_await reader.co_get_row() ) {
         total += reader.row().as< int >();
         if( ++rows == 256 ) {
            rows = 0;
            co_await tao::pq::yield();
         }
      }
      co_return total;
   }

   auto check_results( const strand_type& strand ) -> net::awaitable< void >
   {
      int turns = 0;
      TEST_ASSERT( co_await after_yields( strand, turns ) == 2 );
      co_await switch_sockets( strand );
      TEST_ASSERT( strand.running_in_this_thread() );

      bool ran = false;
      auto op = mark( ran );
      TEST_ASSERT( !ran );
      co_await std::move( op );
      TEST_ASSERT( ran && strand.running_in_this_thread() );
      internal::expect( [ & ] { return op.poll(); } );  // NOLINT(bugprone-use-after-move)
      const auto missing = co_await empty();
      static_assert( std::same_as< decltype( missing ), const std::optional< int > > );
      TEST_ASSERT( !missing );

      const auto moved = co_await make_number();
      static_assert( std::same_as< decltype( moved ), const number > );
      TEST_ASSERT( moved.n == 42 );

      const auto v = co_await internal::make_value( 10 );
      static_assert( std::same_as< decltype( v ), const internal::task_value > );
      TEST_ASSERT( v.remaining > 0 );
      // Fail in poll(), in delivery preparation and in await_resume().
      for( int i = 0; i < 3; ++i ) {
         try {
            (void)co_await internal::make_value( i );
         }
         catch( const internal::move_failure& ) {
            continue;
         }
         TEST_FAILED;
      }

      // Hand off a pending task after the requested socket event.
      auto connecting = connect( internal::test_database() );
      TEST_ASSERT( !connecting.poll() );
      const auto interest = connecting.interest();
      TEST_ASSERT( !interest.read && interest.write );
      internal::wait_for_interest( interest, PQgetCurrentTimeUSec() + 10'000'000 );

      const auto c = co_await std::move( connecting );
      TEST_ASSERT( c->is_idle() && strand.running_in_this_thread() );

      try {
         (void)co_await receive( c->execute_start( "SELECT 1 / 0" ) );
         TEST_FAILED;
      }
      catch( const division_by_zero& e ) {
         TEST_ASSERT( e.sqlstate == "22012" );
      }
      const auto r = co_await nested( *c );
      static_assert( std::same_as< decltype( r ), const result > );
      TEST_ASSERT( ( r.as< int >() == 42 ) && c->is_idle() );
      TEST_ASSERT( co_await sum_rows( *c ) == 131328 );
      TEST_ASSERT( c->is_idle() );
      TEST_ASSERT( strand.running_in_this_thread() );
   }

   auto cancel_at_yield( net::any_io_executor executor, net::cancellation_signal& signal, bool& ran, std::shared_ptr< int > ) -> task< void >
   {
      // Queue cancellation ahead of the continuation posted by the driver.
      net::post( executor, [ &signal ] { signal.emit( net::cancellation_type::terminal ); } );
      co_await yield();
      ran = true;
   }

   auto tracked_query( query_attempt query, bool& started ) -> task< result >
   {
      started = true;
      co_return co_await std::move( query );
   }

   auto already_cancelled( net::cancellation_signal& signal ) -> net::awaitable< void >
   {
      const auto c = co_await connect( internal::test_database() );
      bool started = false;
      auto op = tracked_query( c->execute_start( "SELECT 42" ), started );
      auto state = co_await net::this_coro::cancellation_state;
      signal.emit( net::cancellation_type::terminal );
      TEST_ASSERT( state.cancelled() == net::cancellation_type::terminal );

      // Asio rejects the await before moving the named task.
      try {
         (void)co_await std::move( op );
         TEST_FAILED;
      }
      catch( const wait_error& e ) {
         TEST_ASSERT( e.code() == net::error::operation_aborted );
         TEST_ASSERT( !started && c->is_open() && !c->is_idle() );
      }

      // The earlier signal is not replayed to the newly initiated operation.
      co_await net::this_coro::throw_if_cancelled( false );
      TEST_ASSERT( state.cancelled() == net::cancellation_type::terminal );
      const auto r = co_await std::move( op );  // NOLINT(bugprone-use-after-move)
      TEST_ASSERT( started && ( r.as< int >() == 42 ) && c->is_idle() );

      // A new terminal signal still reaches the driver.
      state.clear();
      bool resumed = false;
      const auto executor = co_await net::this_coro::executor;
      try {
         co_await cancel_at_yield( executor, signal, resumed, {} );
         TEST_FAILED;
      }
      catch( const wait_error& e ) {
         TEST_ASSERT( e.code() == net::error::operation_aborted );
         TEST_ASSERT( state.cancelled() == net::cancellation_type::terminal );
         TEST_ASSERT( !resumed );
      }

      // The rejected temporary destroys its pending query before the catch.
      co_await net::this_coro::throw_if_cancelled( true );
      started = false;
      try {
         (void)co_await tracked_query( c->execute_start( "SELECT 1" ), started );
         TEST_FAILED;
      }
      catch( const wait_error& e ) {
         TEST_ASSERT( e.code() == net::error::operation_aborted );
         TEST_ASSERT( !started && !c->is_open() );
      }
   }

   void check_already_cancelled()
   {
      net::io_context context;
      net::cancellation_signal signal;
      auto done = net::co_spawn( net::make_strand( context ), already_cancelled( signal ), net::bind_cancellation_slot( signal.slot(), net::use_future ) );
      context.run();
      done.get();
   }

   auto cancel_before_poll( net::cancellation_signal& signal, bool& ran, const bool after_yield ) -> net::awaitable< void >
   {
      auto owner = std::make_shared< int >( 0 );
      const std::weak_ptr< int > frame = owner;
      const auto executor = co_await net::this_coro::executor;
      auto op = after_yield ? cancel_at_yield( executor, signal, ran, std::move( owner ) ) : mark( ran, std::move( owner ) );
      if( !after_yield ) {
         // On the same strand, cancellation runs after initiation but before the first poll.
         net::post( executor, [ &signal, &ran, frame ] {
            TEST_ASSERT( !ran && !frame.expired() );
            signal.emit( net::cancellation_type::terminal );
         } );
      }
      try {
         co_await std::move( op );
         TEST_FAILED;
      }
      catch( const wait_error& e ) {
         TEST_ASSERT( e.code() == net::error::operation_aborted );
         TEST_ASSERT( frame.expired() );
      }
   }

   void check_cancel_before_poll( const bool after_yield )
   {
      net::io_context context;
      net::cancellation_signal signal;
      bool ran = false;
      int completions = 0;
      auto done = [ & ]( const std::exception_ptr& error ) {
         TEST_ASSERT( !error );
         ++completions;
      };
      net::co_spawn( net::make_strand( context ), cancel_before_poll( signal, ran, after_yield ), net::bind_cancellation_slot( signal.slot(), done ) );
      context.run();
      TEST_ASSERT( !ran && ( completions == 1 ) );
   }

   auto finish_copy( nonblocking_table_writer& writer ) -> task< std::size_t >
   {
      co_return co_await writer.co_commit();
   }

   enum class suspension : unsigned char
   {
      initial,
      queued,
      yielded,
      waiting
   };

   auto suspend( suspension& stage, std::shared_ptr< int >, nonblocking_table_writer* writer ) -> task< void >
   {
      stage = suspension::yielded;
      co_await yield();
      stage = suspension::waiting;
      if( writer ) {
         (void)co_await finish_copy( *writer );
      }
      else {
         // The first connection poll always requests a writable socket.
         (void)co_await connect( internal::test_database() );
      }
      TEST_FAILED;
   }

   auto await_shutdown( suspension& stage, bool& ordered, nonblocking_table_writer* writer ) -> net::awaitable< void >
   {
      struct caller_guard
      {
         std::weak_ptr< int > task_frame;
         bool& ordered;

         ~caller_guard()
         {
            ordered = task_frame.expired();
         }
      };

      // The task parameter exists even if the first posted poll never runs.
      auto owner = std::make_shared< int >( 0 );
      const caller_guard guard{ owner, ordered };
      stage = suspension::queued;
      co_await suspend( stage, std::move( owner ), writer );
      TEST_FAILED;
   }

   void check_shutdown( const suspension stop, nonblocking_table_writer* writer = nullptr )
   {
      using namespace std::chrono_literals;
      bool ordered = false;
      auto stage = suspension::initial;
      {
         net::io_context context;
         // Create the reactor first so the strand shuts down before the socket wait.
         net::steady_timer timer( context );
         net::co_spawn( net::make_strand( context ), await_shutdown( stage, ordered, writer ), []( std::exception_ptr ) { TEST_FAILED; } );
         while( stage != stop ) {
            TEST_ASSERT( context.run_one_for( 5s ) == 1 );
         }
         TEST_ASSERT( !ordered );
         if( writer ) {
            // The poll that started the commit has returned without dispatching another handler.
            const auto interest = writer->interest();
            TEST_ASSERT( interest.read && interest.write );
         }
      }
      TEST_ASSERT( ordered );
   }

   enum class action : unsigned char
   {
      release,
      cancel_during_poll,
      cancel_during_wait,
      shutdown
   };

   auto pending( connection& c, bool& started, net::cancellation_signal* cancel ) -> task< int >
   {
      auto q = c.execute_start( "SELECT 42 FROM pg_advisory_xact_lock(17425, pg_backend_pid())" );
      started = true;
      if( cancel ) {
         cancel->emit( net::cancellation_type::terminal );
      }
      co_return ( co_await std::move( q ) ).as< int >();
   }

   auto wait( connection& c, bool& started, net::cancellation_signal& signal, const action finish ) -> net::awaitable< void >
   {
      try {
         const auto n = co_await pending( c, started, ( finish == action::cancel_during_poll ) ? &signal : nullptr );
         TEST_ASSERT( ( finish == action::release ) && ( n == 42 ) && c.is_idle() );
      }
      catch( const wait_error& e ) {
         TEST_ASSERT( ( finish == action::cancel_during_poll ) || ( finish == action::cancel_during_wait ) );
         TEST_ASSERT( e.code() == net::error::operation_aborted );
         // The driver must abandon the query before resuming the caller.
         TEST_ASSERT( !c.is_open() );
      }
   }

   void check_wait( const action finish )
   {
      using namespace std::chrono_literals;
      const auto info = internal::test_database();
      const auto c = connection::create( info );
      const auto other = connection::create( info );
      const auto blocker = other->transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17425, $1::integer)", c->backend_pid() );

      net::cancellation_signal signal;
      bool started = false;
      {
         net::io_context context;
         auto done = net::co_spawn( context, wait( *c, started, signal, finish ), net::bind_cancellation_slot( signal.slot(), net::use_future ) );
         while( !started ) {
            TEST_ASSERT( context.run_one_for( 5s ) == 1 );
         }
         if( finish == action::cancel_during_wait ) {
            signal.emit( net::cancellation_type::terminal );
         }
         else if( finish == action::release ) {
            blocker->rollback();
         }
         if( finish != action::shutdown ) {
            context.run();
            done.get();
         }
      }
      TEST_ASSERT( c->is_open() == ( finish == action::release ) );
   }

   auto read_batches( nonblocking_table_reader& reader, int& total, bool& ran ) -> net::awaitable< void >
   {
      const auto executor = co_await net::this_coro::executor;
      TEST_ASSERT( co_await read_batch( reader, total ) );
      TEST_ASSERT( total == 256 );

      // Work already queued on the strand must run before the next batch
      // changes the total, even if libpq has buffered the remaining rows.
      net::post( executor, [ &total, &ran ] {
         TEST_ASSERT( total == 256 );
         ran = true;
      } );
      TEST_ASSERT( co_await read_batch( reader, total ) );
      TEST_ASSERT( ran && ( total == 512 ) );
      TEST_ASSERT( !co_await read_batch( reader, total ) );
   }

   void check_batches()
   {
      const auto c = connection::create( internal::test_database() );
      auto reader = table_reader::start( c->direct(), "COPY (SELECT 1 FROM generate_series(1, 512)) TO STDOUT" );
      TEST_ASSERT( internal::complete_attempt( reader ) );
      int total = 0;
      bool ran = false;
      net::io_context context;
      auto done = net::co_spawn( net::make_strand( context ), read_batches( reader, total, ran ), net::use_future );
      context.run();
      done.get();
      TEST_ASSERT( ( total == 512 ) && c->is_idle() );

      // A partial batch must still read and check the final response.
      auto failing = table_reader::start( c->direct(), "COPY (SELECT 1 / i FROM generate_series(1, 0, -1) i) TO STDOUT" );
      TEST_ASSERT( internal::complete_attempt( failing ) );
      int partial = 0;
      internal::expect< division_by_zero >( [ & ] { return internal::complete_attempt( read_batch( failing, partial ) ); } );
      TEST_ASSERT( ( partial == 1 ) && c->is_idle() );
   }

   auto cancel_copy( nonblocking_table_writer& writer, const strand_type& strand, net::cancellation_signal& signal ) -> task< void >
   {
      TEST_ASSERT( strand.running_in_this_thread() );
      // The strand runs this callback only after the current poll has installed both waits.
      net::post( strand, [ &writer, &signal ] {
         const auto interest = writer.interest();
         TEST_ASSERT( interest.read && interest.write );
         signal.emit( net::cancellation_type::terminal );
      } );
      (void)co_await finish_copy( writer );
   }

   auto wait_for_copy( nonblocking_table_writer& writer, const strand_type& strand, net::cancellation_signal& signal ) -> net::awaitable< void >
   {
      try {
         co_await cancel_copy( writer, strand, signal );
         TEST_FAILED;
      }
      catch( const wait_error& e ) {
         TEST_ASSERT( strand.running_in_this_thread() );
         TEST_ASSERT( e.code() == net::error::operation_aborted );
      }
   }

   void check_copy( const action finish )
   {
      const auto info = internal::test_database();
      const auto c = connection::create( info );
      const auto other = connection::create( info );
      // Block the first row so the second fills the socket's send buffer.
      c->execute( "CREATE TEMP TABLE slow_copy (value text)" );
      c->execute( "CREATE FUNCTION pg_temp.slow_write() RETURNS trigger LANGUAGE plpgsql AS $$ "
                  "BEGIN PERFORM pg_advisory_xact_lock(17425,pg_backend_pid()); RETURN NEW; END $$" );
      c->execute( "CREATE TRIGGER slow_write BEFORE INSERT ON slow_copy FOR EACH ROW EXECUTE FUNCTION pg_temp.slow_write()" );
      const auto blocker = other->transaction();
      blocker->execute( "SELECT pg_advisory_xact_lock(17425, $1::integer)", c->backend_pid() );
      auto writer = table_writer::start( c->direct(), "COPY slow_copy FROM STDIN" );
      TEST_ASSERT( internal::complete_attempt( writer ) );
      writer.insert( "first" );
      TEST_ASSERT( internal::complete_attempt( writer ) );
      constexpr std::size_t bytes = 8 * 1024 * 1024;
      writer.insert( std::string( bytes, 'x' ) );

      if( finish == action::shutdown ) {
         check_shutdown( suspension::waiting, &writer );
      }
      else {
         TEST_ASSERT( finish == action::cancel_during_wait );
         net::io_context context;
         const auto strand = net::make_strand( context );
         net::cancellation_signal signal;
         int completions = 0;
         auto done = [ & ]( const std::exception_ptr& error ) {
            TEST_ASSERT( !error );
            ++completions;
         };
         net::co_spawn( strand, wait_for_copy( writer, strand, signal ), net::bind_cancellation_slot( signal.slot(), done ) );
         run_on_two_threads( context );
         TEST_ASSERT( completions == 1 );
      }
      TEST_ASSERT( c->is_open() );

      // The borrow has ended. Wait for readiness before resuming the commit.
      blocker->rollback();
      internal::wait_for_interest( writer.interest(), PQgetCurrentTimeUSec() + 10'000'000 );
      TEST_ASSERT( internal::complete_attempt( finish_copy( writer ) ) == 2 );
      TEST_ASSERT( c->is_idle() );
      TEST_ASSERT( c->execute( "SELECT max(length(value)) FROM slow_copy" ).as< std::size_t >() == bytes );
   }

   struct initiation_failure
   {};

   struct failed_wait
   {
      int started;

      void operator()( auto&, const driver::error_code& ) const
      {
         TEST_FAILED;  // A failed initiation must never resume the task.
      }
   };

   struct failing_driver : driver
   {
      static void wait_either( descriptor& socket, auto& next )
      {
         const auto started = next.self.started;
         auto handler = net::bind_executor( socket.get_executor(), std::move( next ) );
         if( started == 1 ) {
            // Throw from the second operation while the first waits for input.
            net::deferred_t token;
            auto fail = net::async_initiate< net::deferred_t, void( error_code ) >(
               []( auto ) { throw initiation_failure(); }, token );
            auto group = net::experimental::make_parallel_group(
               socket.async_wait( descriptor::wait_read, net::deferred ), std::move( fail ) );
            group.async_wait( net::experimental::wait_for_one(), std::move( handler ) );
            TEST_FAILED;
         }
         if( started == 2 ) {
            // The group can still deliver a completion after setup throws.
            driver::wait_either( socket, handler );
         }
         throw initiation_failure();
      }
   };

   void check_failure_after_waits( const int started )
   {
      using namespace std::chrono_literals;
      int sockets[ 2 ];
      TEST_ASSERT( socketpair( AF_UNIX, SOCK_STREAM, 0, sockets ) == 0 );
      net::io_context context;
      auto watch = std::make_shared< internal::asio_borrowed_socket< driver::descriptor > >( context.get_executor() );
      watch->socket.assign( sockets[ 0 ] );
      const std::weak_ptr registration = watch;
      bool ran = false;
      auto owner = std::make_shared< int >( 0 );
      const std::weak_ptr< int > frame = owner;
      net::post( context, [ & ] {
         internal::asio_task_pending< void, failing_driver, failed_wait > next{ { started }, mark( ran, std::move( owner ) ), std::move( watch ) };
         next.wait_either();
      } );
      internal::expect< initiation_failure >( [ & ] { context.run(); } );
      if( const auto remaining = registration.lock() ) {
         TEST_ASSERT( !remaining->socket.is_open() );
      }
      // Drain cancellation without making the socket readable.
      context.run_for( 1s );
      TEST_ASSERT( context.stopped() && registration.expired() );
      TEST_ASSERT( frame.expired() && !ran );
      TEST_ASSERT( close( sockets[ 0 ] ) == 0 );
      TEST_ASSERT( close( sockets[ 1 ] ) == 0 );
   }

   void check_either()
   {
      // Reproduce a write-ready socket with no readable input independently
      // of libpq's output buffering and the operating system's send buffer.
      int sockets[ 2 ];
      TEST_ASSERT( socketpair( AF_UNIX, SOCK_STREAM, 0, sockets ) == 0 );
      net::io_context context;
      bool written = false;
      {
         internal::asio_borrowed_socket< driver::descriptor > watch( context.get_executor() );
         watch.socket.assign( sockets[ 0 ] );
         auto done = net::bind_executor( context, [ & ]( const auto& order, auto, const auto& error ) {
            TEST_ASSERT( ( order.front() == 1 ) && !error );
            written = true;
         } );
         driver::wait_either( watch.socket, done );
         context.run();
      }
      TEST_ASSERT( written );
      TEST_ASSERT( close( sockets[ 0 ] ) == 0 );
      TEST_ASSERT( close( sockets[ 1 ] ) == 0 );
   }

   void run()
   {
      check_associations();
      check_failure_after_waits( 0 );
      check_failure_after_waits( 1 );
      check_failure_after_waits( 2 );
      check_shutdown( suspension::queued );
      check_shutdown( suspension::yielded );
      check_shutdown( suspension::waiting );
      net::io_context context;
      const auto strand = net::make_strand( context );
      auto done = net::co_spawn( strand, check_results( strand ), net::use_future );
      run_on_two_threads( context );
      done.get();
      check_already_cancelled();
      check_cancel_before_poll( false );
      check_cancel_before_poll( true );
      check_either();
      check_batches();
      check_copy( action::cancel_during_wait );
      check_copy( action::shutdown );
      check_wait( action::release );
      check_wait( action::cancel_during_poll );
      check_wait( action::cancel_during_wait );
      check_wait( action::shutdown );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
