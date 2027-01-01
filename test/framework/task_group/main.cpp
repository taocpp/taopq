// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/experimental/glib.hpp>
#include <tao/pq/experimental/libevent.hpp>
#include <tao/pq/experimental/libuv.hpp>
#include <tao/pq/experimental/qt.hpp>

#include "framework/task_queries.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <concepts>
#include <exception>
#include <expected>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QTimer>

#include <tao/pq/log.hpp>

namespace
{
   using namespace std::chrono_literals;
   using clock_type = std::chrono::steady_clock;
   using tao::pq::internal::expect;
   using tao::pq::task;
   using tao::pq::with_error_handler;

   constexpr auto unexpected = []( auto&&... ) { TEST_FAILED; };

   auto immediate() -> task< int >
   {
      co_return 42;
   }

   auto increment( int& count ) -> task< void >
   {
      ++count;
      co_return;
   }

   auto move_only() -> task< std::unique_ptr< int > >
   {
      co_await tao::pq::yield();
      co_return std::make_unique< int >( 42 );
   }

   auto fetch( tao::pq::connection& c ) -> task< tao::pq::result >
   {
      co_return co_await c.execute_start( "SELECT 42" );
   }

   auto during_poll( auto action ) -> task< void >
   {
      action();
      co_await tao::pq::yield();
      TEST_FAILED;
   }

   template< typename Group, typename Callback >
   concept accepts = requires( Group& group, Callback callback ) {
      { group.submit( immediate(), callback ) } -> std::same_as< tao::pq::request_handle >;
   };

   void check_delivery( auto& group, const auto& dispatch )
   {
      using group_type = std::remove_reference_t< decltype( group ) >;
      static_assert( !std::move_constructible< group_type > );
      static_assert( accepts< group_type, void ( * )( std::expected< int, std::exception_ptr > ) > );
      static_assert( !accepts< group_type, void ( * )( int ) > );

      int count = 0;
      tao::pq::request_handle first;
      TEST_ASSERT( first.done() );
      first = group.submit( immediate(), [ & ]( auto result ) {
         TEST_ASSERT( first.done() && group.empty() && ( result.value() == 42 ) );
         group.submit( increment( count ), [ & ]( std::expected< void, std::exception_ptr > done ) {
            TEST_ASSERT( done && ( count == 1 ) );
            ++count;
         } );
      } );
      TEST_ASSERT( !first.done() && !group.empty() && ( count == 0 ) );
      dispatch();
      TEST_ASSERT( first.done() && ( count == 0 ) );
      first.abandon();
      dispatch();
      TEST_ASSERT( group.empty() && ( count == 2 ) );

      {
         const auto db = with_error_handler( group, unexpected );
         db.submit( increment( count ) );
         db.submit( increment( count ), clock_type::now() + 5s );
         db.submit( increment( count ), [ & ] { ++count; } );
         db.submit( move_only(), [ &count, add = std::make_unique< int >( 1 ) ]( std::unique_ptr< int > value ) {
            TEST_ASSERT( *value == 42 );
            count += *add;
         } );
      }
      while( !group.empty() ) {
         dispatch();
      }
      TEST_ASSERT( count == 7 );

      std::exception_ptr failure;
      const auto db = with_error_handler( group, [ & ]( auto e ) { failure = e; } );
      const auto throws = []( int ) { throw std::domain_error( "delivery" ); };
      db.submit( immediate(), throws );
      dispatch();
      TEST_ASSERT( failure );
      expect< std::domain_error >( [ & ] { std::rethrow_exception( failure ); } );
      failure = nullptr;

      const auto separate = db.on_completion_error( [ & ]( auto e ) {
         expect< std::domain_error >( [ & ] { std::rethrow_exception( e ); } );
         ++count;
      } );
      separate.submit( immediate(), clock_type::now() + 5s, throws );
      dispatch();
      TEST_ASSERT( !failure && ( count == 8 ) );
      separate.submit( increment( count ), clock_type::time_point::min() );
      dispatch();
      TEST_ASSERT( failure && ( count == 8 ) );
      expect< tao::pq::timeout_reached >( [ & ] { std::rethrow_exception( failure ); } );
   }

   template< typename Group >
   void check_lifetime( auto* context, const auto& dispatch )
   {
      auto group = std::make_unique< Group >( context );
      int count = 0;
      auto handle = group->submit( increment( count ), unexpected );
      const auto copy = handle;
      group->submit( increment( count ), unexpected );
      handle.abandon();
      TEST_ASSERT( copy.done() && !group->empty() );
      group->abandon();
      TEST_ASSERT( group->empty() );

      handle = group->submit( after_yield( immediate() ), unexpected );
      dispatch();
      TEST_ASSERT( !handle.done() && ( count == 0 ) );
      handle.abandon();
      TEST_ASSERT( group->empty() );
      // The next two callbacks destroy their own group, at different stages.
      handle = group->submit( immediate(), [ & ]( auto result ) {
         TEST_ASSERT( result && group->empty() );
         group.reset();
         ++count;
      } );
      dispatch();
      TEST_ASSERT( !group && handle.done() && ( count == 1 ) );

      group = std::make_unique< Group >( context );
      handle = group->submit( during_poll( [ & ] {
                                 group.reset();
                                 TEST_ASSERT( handle.done() );
                                 ++count;
                              } ),
                              unexpected );
      dispatch();
      TEST_ASSERT( !group && handle.done() && ( count == 2 ) );
      handle.abandon();
   }

   template< typename Group >
   void check_database( auto* context, const auto& dispatch )
   {
      const auto info = tao::pq::internal::test_database();
      const auto c = tao::pq::connection::create( info );
      const auto other = tao::pq::connection::create( info );
      Group group( context );
      int answer = 0;
      int phase = 0;
      group.submit( yielding_query( *c, phase ), clock_type::now() + 5s, [ & ]( auto result ) { answer = result.value(); } );
      dispatch();
      check_turns( phase, *c, *other, dispatch );
      TEST_ASSERT( group.empty() && ( answer == 42 ) );

      std::exception_ptr failure;
      const auto db = with_error_handler( group, [ & ]( auto e ) { failure = e; } ).on_completion_error( unexpected );
      db.submit( after_yield( divide( *c, 0 ) ), unexpected );
      while( !group.empty() ) {
         dispatch();
      }
      TEST_ASSERT( failure && c->is_idle() );
      expect< tao::pq::division_by_zero >( [ & ] { std::rethrow_exception( failure ); } );
      failure = nullptr;
      answer = 0;
      db.submit( sum( *c, *other ), [ & ]( int value ) { answer = value; } );
      while( !group.empty() ) {
         dispatch();
      }
      TEST_ASSERT( !failure && ( answer == 42 ) );

      // Abandon one socket from the other's success callback. The result
      // has no default constructor and remains usable after abandonment.
      const auto slow = tao::pq::connection::create( info );
      const auto lock = hold_query( *slow, *other );
      const auto request = db.submit( blocked( *slow ), unexpected );
      dispatch();
      TEST_ASSERT( !request.done() && !slow->is_idle() );
      answer = 0;
      db.submit( fetch( *c ), [ & ]( tao::pq::result result ) {
         TEST_ASSERT( !group.empty() );
         request.abandon();
         TEST_ASSERT( request.done() && !slow->is_open() && group.empty() );
         answer = result.as< int >();
      } );
      while( !group.empty() ) {
         dispatch();
      }
      TEST_ASSERT( !failure && ( answer == 42 ) );
      lock->rollback();

      // Destroy a group with both a watch and timer armed. No loop turns
      // between destruction and checking that the task released its socket.
      const auto pending = tao::pq::connection::create( info );
      const auto blocker = hold_query( *pending, *other );
      {
         Group active( context );
         active.submit( blocked( *pending ), clock_type::now() + 5s, unexpected );
         dispatch();
         TEST_ASSERT( !pending->is_idle() && pending->is_open() );
      }
      TEST_ASSERT( !pending->is_open() );
      blocker->rollback();

      const auto held = hold_query( *c, *other );
      const auto deadline = clock_type::now() + 100ms;
      db.submit( blocked( *c ), deadline, unexpected );
      dispatch();
      TEST_ASSERT( !c->is_idle() && c->is_open() );
      while( !group.empty() ) {
         dispatch();
      }
      TEST_ASSERT( failure && !c->is_open() && ( clock_type::now() >= deadline ) );
      expect< tao::pq::timeout_reached >( [ & ] { std::rethrow_exception( failure ); } );
      held->rollback();
   }

   template< typename Group >
   void check_group( auto* context, const auto& dispatch )
   {
      Group tasks( context );
      check_delivery( tasks, dispatch );
      check_lifetime< Group >( context, dispatch );
      check_database< Group >( context, dispatch );
   }

   void check_qt_context()
   {
      auto parent = std::make_unique< QObject >();
      tao::pq::qt::task_group tasks( parent.get() );
      // Destruction while a queued continuation is pending.
      tasks.submit( after_yield( immediate() ), unexpected );
      QCoreApplication::processEvents();
      TEST_ASSERT( !tasks.empty() );
      parent.reset();
      TEST_ASSERT( tasks.empty() );
      expect( [ & ] { return tasks.submit( immediate(), unexpected ); } );
      QCoreApplication::processEvents();

      // A modal dialog can process events during the active poll.
      QObject context;
      auto group = std::make_unique< tao::pq::qt::task_group >( &context );
      bool returned = false;
      group->submit( during_poll( [ & ] {
                        QEventLoop nested;
                        QTimer::singleShot( 0, &nested, [ & ] {
                           group.reset();
                           nested.quit();
                        } );
                        nested.exec();
                        returned = true;
                     } ),
                     unexpected );
      QCoreApplication::processEvents();
      TEST_ASSERT( returned && !group );
      QCoreApplication::processEvents();
   }

   // Control the registration boundary without depending on a timer firing
   // early or on a particular event library exhausting native resources.
   struct test_loop
   {
      tao::pq::internal::group_request* pending = nullptr;
      bool reject = false;
   };

   struct test_registration
   {
      using context_type = test_loop*;
      test_loop* loop;
      tao::pq::internal::group_request& receiver;

      void schedule()
      {
         TEST_ASSERT( !loop->pending );
         loop->pending = &receiver;
         if( loop->reject ) {
            throw std::range_error( "registration failed" );
         }
      }

      void watch( tao::pq::socket_interest, tao::pq::internal::group_deadline )
      {
         schedule();
      }

      void stop() noexcept
      {
         loop->pending = nullptr;
      }
   };

   auto finish_at( const clock_type::time_point deadline ) -> task< int >
   {
      std::this_thread::sleep_until( deadline );
      co_return 42;
   }

   void check_driver()
   {
      test_loop loop;
      tao::pq::internal::basic_task_group< test_registration > tasks( &loop );
      loop.reject = true;
      expect< std::range_error >( [ & ] { return tasks.submit( immediate(), unexpected ); } );
      TEST_ASSERT( tasks.empty() && !loop.pending );
      loop.reject = false;

      int answer = 0;
      const auto deadline = clock_type::now() + 50ms;
      tasks.submit( finish_at( deadline ), deadline, [ & ]( auto result ) { answer = result.value(); } );
      loop.pending->ready();
      TEST_ASSERT( ( clock_type::now() >= deadline ) && ( answer == 42 ) );

      const auto info = tao::pq::internal::test_database();
      const auto c = tao::pq::connection::create( info );
      const auto other = tao::pq::connection::create( info );
      const auto held = hold_query( *c, *other );
      std::exception_ptr failure;
      tasks.submit( blocked( *c ), clock_type::now() + 5s, [ & ]( auto result ) {
         TEST_ASSERT( !result && tasks.empty() && !loop.pending && !c->is_open() );
         failure = result.error();
      } );
      loop.pending->ready();
      TEST_ASSERT( loop.pending && !c->is_idle() );
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.consume_input.before = []( const auto& ) { TEST_FAILED; };
      c->set_log_handler( logger );
      loop.pending->timeout();
      TEST_ASSERT( loop.pending && !failure );
      loop.reject = true;
      loop.pending->timeout();
      TEST_ASSERT( failure );
      expect< std::range_error >( [ & ] { std::rethrow_exception( failure ); } );
      held->rollback();

      loop.reject = false;
      failure = nullptr;
      tasks.submit( immediate(), [ & ]( auto result ) {
         TEST_ASSERT( !result && !loop.pending );
         failure = result.error();
      } );
      const auto error = std::make_exception_ptr( std::runtime_error( "wait failed" ) );
      loop.pending->fail( error );
      TEST_ASSERT( failure == error );
   }

   void check_groups()
   {
      check_driver();
      const std::unique_ptr< GMainContext, decltype( &g_main_context_unref ) > context( g_main_context_new(), g_main_context_unref );
      check_group< tao::pq::glib::task_group >( context.get(), [ & ] {
         while( !g_main_context_iteration( context.get(), TRUE ) ) {
         }
      } );
      TEST_ASSERT( !g_main_context_iteration( context.get(), FALSE ) );

      const std::unique_ptr< event_base, decltype( &event_base_free ) > base( event_base_new(), event_base_free );
      TEST_ASSERT( base );
      check_group< tao::pq::libevent::task_group >( base.get(), [ & ] {
         TEST_ASSERT( event_base_loop( base.get(), EVLOOP_ONCE ) == 0 );
      } );
      TEST_ASSERT( event_base_loop( base.get(), EVLOOP_NONBLOCK ) == 1 );

      uv_loop_t loop;
      TEST_ASSERT( uv_loop_init( &loop ) == 0 );
      check_group< tao::pq::libuv::task_group >( &loop, [ & ] { uv_run( &loop, UV_RUN_NOWAIT ); } );
      TEST_ASSERT( uv_run( &loop, UV_RUN_DEFAULT ) == 0 );
      TEST_ASSERT( uv_loop_close( &loop ) == 0 );

      QObject parent;
      check_group< tao::pq::qt::task_group >( &parent, [] { QCoreApplication::processEvents(); } );
      check_qt_context();
      QCoreApplication::sendPostedEvents( nullptr, QEvent::DeferredDelete );
   }
}  // namespace

auto main( int argc, char* argv[] ) -> int
{
   QCoreApplication app( argc, argv );
   return tao::pq::internal::run_test( check_groups );
}
