// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/log.hpp>

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <cstddef>
#include <exception>
#include <format>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   [[nodiscard]] auto to_millis( std::chrono::steady_clock::time_point end ) noexcept
   {
      return std::chrono::duration_cast< std::chrono::milliseconds >( end - std::chrono::steady_clock::now() ).count();
   }

   void check_log_operation( const std::shared_ptr< tao::pq::connection >& conn )
   {
      using logger = tao::pq::log;
      using flush_operation = decltype( logger::connection.flush );
      static_assert( !std::is_base_of_v< decltype( logger::connection.flush.before ), flush_operation > );
      static_assert( !std::is_invocable_v< flush_operation&, tao::pq::connection& > );
      static_assert( !std::is_assignable_v< flush_operation&, decltype( logger::connection.flush.before ) > );
      logger config;
      auto& flush = config.connection.flush;
      std::vector< std::string > events;
      flush_operation source{
         .before = [ & ]( auto& ) { events.emplace_back( "before" ); },
         .result = [ & ]( auto&, int ) { events.emplace_back( "result" ); }
      };
      flush = source;
      source = {};
      TEST_ASSERT( !source.before && !source.result );
      TEST_ASSERT( flush.before && flush.result );

      conn->set_log_handler( std::make_shared< const logger >( config ) );
      TEST_ASSERT( conn->try_flush() );
      flush.before = nullptr;
      conn->set_log_handler( std::make_shared< const logger >( config ) );
      TEST_ASSERT( conn->try_flush() );
      flush.before = [ & ]( auto& ) { events.emplace_back( "replacement" ); };
      flush.result = nullptr;
      conn->set_log_handler( std::make_shared< const logger >( config ) );
      TEST_ASSERT( conn->try_flush() );
      flush = {};
      conn->set_log_handler( std::make_shared< const logger >( config ) );
      TEST_ASSERT( conn->try_flush() );
      conn->reset_log_handler();
      TEST_ASSERT( events == std::vector< std::string >{ "before", "result", "result", "replacement" } );
   }

   void check_log_dispatch( tao::pq::connection& conn )
   {
      constexpr auto event = &tao::pq::log::connection_t::flush;
      std::vector< std::string > events;
      // An always-throwing callable makes MSVC flag result dispatch as unreachable (C4702).
      bool fail = false;
      const auto call = [ & ] {
         if( fail ) {
            events.emplace_back( "failure" );
            throw 3;
         }
         events.emplace_back( "call" );
         return -1;
      };
      TEST_ASSERT( tao::pq::internal::connection_log( conn ).call( event, conn, call ) == -1 );
      TEST_ASSERT( events == std::vector< std::string >{ "call" } );

      events.clear();
      auto log = std::make_shared< tao::pq::log >();
      log->connection.flush.before = [ & ]( auto& ) {
         events.emplace_back( "before" );
         throw 1;
      };
      log->connection.flush.result = [ & ]( auto&, int value ) {
         TEST_ASSERT( value == -1 );
         events.emplace_back( "result" );
         throw 2;
      };
      conn.set_log_handler( std::move( log ) );
      const auto logger = tao::pq::internal::connection_log( conn );
      TEST_ASSERT( logger.call( event, conn, call ) == -1 );
      TEST_ASSERT( events == std::vector< std::string >{ "before", "call", "result" } );

      events.clear();
      fail = true;
      try {
         logger.call( event, conn, call );
         TEST_FAILED;
      }
      catch( int error ) {
         TEST_ASSERT( error == 3 );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "before", "failure" } );
      conn.reset_log_handler();
   }

   void check_is_busy_logging( tao::pq::connection& conn )
   {
      std::vector< std::string > events;
      tao::pq::log config;
      config.connection.is_busy.before = [ & ]( const auto& c ) {
         TEST_ASSERT( &c == &conn );
         TEST_ASSERT( events.empty() );
         events.emplace_back( "before" );
         TEST_THROWS( c.is_busy() );
      };
      conn.set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      TEST_ASSERT( !conn.is_busy() );
      TEST_ASSERT( events == std::vector< std::string >{ "before" } );

      events.clear();
      config.connection.is_busy.before = [ & ]( const auto& ) {
         events.emplace_back( "before" );
         throw std::runtime_error( "logging failed" );
      };
      config.connection.is_busy.result = [ & ]( const auto& c, int result ) {
         TEST_ASSERT( &c == &conn );
         TEST_ASSERT( result == 0 );
         events.emplace_back( "result" );
      };
      conn.set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      TEST_ASSERT( !conn.is_busy() );
      conn.reset_log_handler();
      TEST_ASSERT( events == std::vector< std::string >{ "before", "result" } );
   }

   void check_recursive_logging( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      tao::pq::log config;
      const auto first = pool->connection();
      const auto second = pool->connection();

      int calls = 0;
      config.connection.is_busy.result = [ & ]( const auto& c, int result ) {
         TEST_ASSERT( result == 0 );
         TEST_ASSERT( ++calls == 1 );
         TEST_THROWS( c.is_busy() );
         throw std::runtime_error( "logging failed" );
      };
      first->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      TEST_ASSERT( !first->is_busy() );
      TEST_ASSERT( calls == 1 );
      calls = 0;
      TEST_ASSERT( !first->is_busy() );
      TEST_ASSERT( calls == 1 );

      // The same callback can observe a second connection, even in a cycle.
      std::vector< const tao::pq::connection* > observed;
      config.connection.is_busy.result = [ & ]( const auto& c, int ) {
         observed.push_back( &c );
         TEST_ASSERT( observed.size() <= 2 );
         if( &c == first.get() ) {
            TEST_ASSERT( !second->is_busy() );
         }
         else {
            TEST_THROWS( first->is_busy() );
         }
      };
      const auto shared = std::make_shared< const tao::pq::log >( config );
      first->set_log_handler( shared );
      second->set_log_handler( shared );
      TEST_ASSERT( !first->is_busy() );
      TEST_ASSERT( observed == std::vector< const tao::pq::connection* >{ first.get(), second.get() } );

      // A failed callback on the second connection leaves the first one guarded.
      observed.clear();
      config.connection.is_busy.result = [ & ]( const auto& c, int ) {
         observed.push_back( &c );
         TEST_ASSERT( observed.size() <= 4 );
         if( &c == second.get() ) {
            throw std::runtime_error( "nested logging failed" );
         }
         TEST_ASSERT( !second->is_busy() );
         TEST_THROWS( c.is_busy() );
         TEST_ASSERT( !second->is_busy() );
      };
      const auto nested = std::make_shared< const tao::pq::log >( config );
      first->set_log_handler( nested );
      second->set_log_handler( nested );
      TEST_ASSERT( !first->is_busy() );
      TEST_ASSERT( !second->is_busy() );
      TEST_ASSERT( observed == std::vector< const tao::pq::connection* >{ first.get(), second.get(), second.get(), second.get() } );

      // Recursive protocol operations are rejected before invoking another callback.
      std::vector< std::string > events;
      config.connection.flush.before = [ & ]( const auto& c ) {
         TEST_ASSERT( events.empty() );
         events.emplace_back( "before" );
         TEST_THROWS( c.is_busy() );
         TEST_THROWS( first->try_flush() );
      };
      config.connection.flush.result = [ & ]( const auto&, int ) { events.emplace_back( "result" ); };
      first->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      TEST_ASSERT( first->try_flush() );
      TEST_ASSERT( events == std::vector< std::string >{ "before", "result" } );

      int borrows = 0;
      config.connection_pool.borrow = [ & ]( const auto&, const auto& c ) {
         if( ++borrows == 1 ) {
            TEST_ASSERT( pool->connection()->is_open() );
            TEST_ASSERT( borrows == 2 );
         }
         TEST_THROWS( c.is_busy() );
      };
      pool->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      TEST_ASSERT( pool->connection()->is_open() );
      TEST_ASSERT( borrows == 2 );
      pool->reset_log_handler();
   }

   void check_connection_logger( tao::pq::connection& conn )
   {
      std::vector< std::string > events;
      auto first = std::make_shared< tao::pq::log >();
      const std::weak_ptr original = first;
      first->connection.send_query.before = [ & ]( const auto&, const auto&... ) {
         TEST_ASSERT( original.use_count() == 1 );
         events.emplace_back( "send" );
      };
      first->connection.send_query.result = [ & ]( const auto&, int ) { events.emplace_back( "sent" ); };
      conn.set_log_handler( std::move( first ) );
      const auto tr = conn.direct();
      tr->send( "SELECT 3" );

      // A pending response does not prevent replacement between calls.
      auto next = std::make_shared< tao::pq::log >();
      const std::weak_ptr replacement = next;
      next->connection.set_single_row_mode.result = [ & ]( const auto&, int result ) {
         TEST_ASSERT( ( replacement.use_count() == 1 ) && ( result == 1 ) );
         events.emplace_back( "single" );
      };
      conn.set_log_handler( std::move( next ) );
      TEST_ASSERT( original.expired() );
      tr->set_single_row_mode();
      conn.reset_log_handler();
      TEST_ASSERT( replacement.expired() );
      TEST_ASSERT( tr->get_result().as< int >() == 3 );
      TEST_ASSERT( tr->get_result().empty() );
      TEST_ASSERT( events == std::vector< std::string >{ "send", "sent", "single" } );
   }

   void check_pool_logger_snapshot( tao::pq::connection_pool& pool )
   {
      std::vector< std::string > events;
      auto logger = std::make_shared< tao::pq::log >();
      const std::weak_ptr original = logger;
      logger->connection_pool.create.before = [ & ]( const auto& ) {
         pool.reset_log_handler();
         TEST_ASSERT( !original.expired() );
         events.emplace_back( "create" );
      };
      logger->connection_pool.create.result = [ & ]( const auto&, const auto& ) { events.emplace_back( "created" ); };
      logger->connection_pool.borrow = [ & ]( const auto&, const auto& ) { events.emplace_back( "borrow" ); };
      pool.set_log_handler( std::move( logger ) );
      {
         const auto conn = pool.connection();
         TEST_ASSERT( !pool.log_handler() && ( conn->log_handler() == original.lock() ) );
      }
      TEST_ASSERT( original.expired() );
      TEST_ASSERT( events == std::vector< std::string >{ "create", "created", "borrow" } );
   }

   void check_connection_events( const std::shared_ptr< tao::pq::connection >& conn )
   {
      std::vector< std::string > events;
      const auto log = std::make_shared< tao::pq::log >();
      auto& hooks = log->connection;
      const auto record_result = [ & ]( const char* event ) {
         return [ &, event ]( const tao::pq::connection& c, int result ) {
            TEST_ASSERT( &c == conn.get() );
            events.emplace_back( std::format( "{} {}", event, result ) );
            throw std::runtime_error( "logging failed" );
         };
      };
      hooks.send_prepare.before = [ & ]( auto& c, const char* name, const char* sql ) {
         TEST_ASSERT( &c == conn.get() );
         TEST_ASSERT( std::string_view( name ) == "log_prepare" );
         TEST_ASSERT( std::string_view( sql ) == "SELECT 42" );
         events.emplace_back( "prepare" );
      };
      hooks.send_prepare.result = record_result( "prepared" );
      hooks.send_describe_prepared.before = [ & ]( auto& c, const char* name ) {
         TEST_ASSERT( &c == conn.get() );
         TEST_ASSERT( std::string_view( name ) == "log_prepare" );
         events.emplace_back( "describe" );
      };
      hooks.send_describe_prepared.result = record_result( "described" );
      hooks.send_close_prepared.before = [ & ]( auto& c, const char* name ) {
         TEST_ASSERT( &c == conn.get() );
         TEST_ASSERT( std::string_view( name ) == "log_prepare" );
         events.emplace_back( "close" );
      };
      hooks.send_close_prepared.result = record_result( "closed" );
      hooks.set_single_row_mode.before = [ & ]( auto& ) { events.emplace_back( "single" ); };
      hooks.set_single_row_mode.result = record_result( "single" );
      TEST_ASSERT( !hooks.set_chunk_mode.before );
      TEST_ASSERT( !hooks.set_chunk_mode.result );
      hooks.set_chunk_mode.before = [ & ]( auto&, int rows ) {
         TEST_ASSERT( rows == 2 );
         events.emplace_back( "chunk" );
      };
      hooks.set_chunk_mode.result = record_result( "chunk" );
      TEST_ASSERT( hooks.set_chunk_mode.before );
      TEST_ASSERT( hooks.set_chunk_mode.result );
      hooks.cancel.before = [ & ]( auto& ) { events.emplace_back( "cancel" ); };
      hooks.cancel.result = record_result( "cancel" );
      conn->set_log_handler( log );

      TEST_THROWS( conn->prepare( "invalid name", "SELECT 42" ) );
      TEST_THROWS( conn->describe( "invalid name" ) );
      TEST_THROWS( conn->deallocate( "invalid name" ) );
      TEST_ASSERT( events.empty() );
      const auto log_prepare = conn->prepare( "log_prepare", "SELECT 42" );
      TEST_ASSERT( conn->execute( log_prepare ).as< int >() == 42 );
      TEST_ASSERT( conn->describe( log_prepare ).columns() == 1 );
      TEST_ASSERT( events == std::vector< std::string >{ "prepare", "prepared 1", "describe", "described 1" } );
      events.clear();
      {
         const auto tr = conn->direct();
         TEST_THROWS( tr->set_single_row_mode() );
         TEST_ASSERT( events.empty() );
         tr->send( "SELECT 42" );
         TEST_THROWS( conn->prepare( "log_prepare", "SELECT 42" ) );
         TEST_THROWS( conn->describe( log_prepare ) );
         TEST_THROWS( conn->deallocate( log_prepare ) );
         TEST_ASSERT( events.empty() );
         tr->set_single_row_mode();
         TEST_ASSERT( tr->get_result().as< int >() == 42 );
         TEST_ASSERT( tr->get_result().empty() );
         TEST_ASSERT( events == std::vector< std::string >{ "single", "single 1" } );
         events.clear();
         TEST_THROWS( tr->set_chunk_mode( { .rows_per_chunk = 2 } ) );
         tr->send( "SELECT generate_series(1,2)" );
         tr->set_chunk_mode( { .rows_per_chunk = 2 } );
         TEST_ASSERT( tr->get_result().size() == 2 );
         TEST_ASSERT( tr->get_result().empty() );
         TEST_ASSERT( events == std::vector< std::string >{ "chunk", "chunk 1" } );
      }
      events.clear();
      conn->deallocate( log_prepare );
      TEST_ASSERT( events == std::vector< std::string >{ "close", "closed 1" } );
      events.clear();
      tao::pq::table_reader reader( conn->direct(), "COPY (SELECT 1) TO STDOUT" );
      reader.cancel();
      reader.cancel();
      TEST_ASSERT( events == std::vector< std::string >{ "cancel", "cancel 1" } );
      conn->reset_log_handler();
   }

   void check_copy_events( const std::shared_ptr< tao::pq::connection >& conn )
   {
      std::vector< std::string > events;
      std::string pending;
      const auto before = [ & ]( const auto& c, const std::string& operation ) {
         TEST_ASSERT( &c == conn.get() );
         TEST_ASSERT( pending.empty() );
         pending = operation;
         throw std::runtime_error( "logging failed" );
      };
      const auto after = [ & ]( const char* operation ) {
         return [ &, operation ]( const auto& c, int result ) {
            TEST_ASSERT( &c == conn.get() );
            TEST_ASSERT( pending.starts_with( operation ) );
            // A nonblocking call can require any number of retries.
            if( result != 0 ) {
               events.emplace_back( std::format( "{} -> {}", pending, result ) );
            }
            pending.clear();
            throw std::runtime_error( "logging failed" );
         };
      };
      const auto log = std::make_shared< tao::pq::log >();
      auto& hooks = log->connection;
      hooks.put_copy_data.before = [ & ]( auto& c, std::size_t bytes ) { before( c, std::format( "write {}", bytes ) ); };
      hooks.put_copy_data.result = after( "write" );
      hooks.put_copy_end.before = [ & ]( auto& c, bool abort ) { before( c, abort ? "end abort" : "end commit" ); };
      hooks.put_copy_end.result = after( "end" );
      hooks.get_copy_data.before = [ & ]( auto& c ) { before( c, "read" ); };
      hooks.get_copy_data.result = after( "read" );
      conn->set_log_handler( log );

      conn->execute( "CREATE TEMP TABLE log_copy ( i INTEGER )" );
      {
         tao::pq::table_writer writer( conn->direct(), "COPY log_copy FROM STDIN" );
         writer.insert( 42 );
         writer.insert_raw( "1234\n" );
         TEST_ASSERT( writer.commit() == 2 );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "write 3 -> 1", "write 5 -> 1", "end commit -> 1" } );
      events.clear();
      {
         tao::pq::table_writer writer( conn->direct(), "COPY log_copy FROM STDIN" );
         writer.insert( 7 );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "write 2 -> 1", "end abort -> 1" } );
      events.clear();
      {
         tao::pq::table_reader reader( conn->direct(), "COPY (SELECT i FROM log_copy ORDER BY i) TO STDOUT" );
         TEST_ASSERT( reader.get_raw_data() == "42\n" );
         TEST_ASSERT( events == std::vector< std::string >{ "read -> 3" } );
         // The destructor drains the second row and the end marker.
      }
      TEST_ASSERT( events == std::vector< std::string >{ "read -> 3", "read -> 5", "read -> -1" } );
      TEST_ASSERT( pending.empty() );
      conn->reset_log_handler();
   }

   void check_failure_events( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      std::vector< std::string > events;
      std::exception_ptr cleanup_error;
      const auto cleanup = [ & ]( const char* event ) {
         return [ &, event ]( auto& ) {
            cleanup_error = std::current_exception();
            TEST_ASSERT( cleanup_error );
            events.emplace_back( event );
            throw std::runtime_error( "logging failed" );
         };
      };
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.timeout = [ & ]( auto& c ) {
         TEST_ASSERT( c.is_open() );
         events.emplace_back( "timeout" );
         throw std::runtime_error( "logging failed" );
      };
      log->connection.invalidated = [ & ]( auto& c ) {
         TEST_ASSERT( !c.is_open() );
         events.emplace_back( "invalidated" );
         throw std::runtime_error( "logging failed" );
      };
      log->transaction.commit_rolled_back = [ & ]( auto& tr ) {
         TEST_ASSERT( tr.connection()->is_idle() );
         events.emplace_back( "rolled back" );
         throw std::runtime_error( "logging failed" );
      };
      log->transaction.commit_outcome_unknown = []( const auto& ) { TEST_FAILED; };
      log->transaction.commit_cleanup_failed = []( const auto& ) { TEST_FAILED; };
      log->pipeline.destructor_finish_failed = cleanup( "pipeline" );
      log->table_reader.destructor_cleanup_failed = cleanup( "reader" );
      log->table_writer.destructor_cleanup_failed = cleanup( "writer" );
      pool->set_log_handler( log );

      {
         const auto c = pool->connection();
         c->transaction()->commit();
         c->transaction()->rollback();
         c->pipeline()->finish();
         c->execute( "CREATE TEMP TABLE log_abort ( i INTEGER )" );
         {
            tao::pq::table_writer writer( c->direct(), "COPY log_abort FROM STDIN" );
            writer.insert( 1 );
         }
         {
            tao::pq::table_reader reader( c->direct(), "COPY (SELECT 1) TO STDOUT" );
         }
         TEST_ASSERT( events.empty() );
         const auto tr = c->transaction();
         TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
         try {
            tr->commit();
            TEST_FAILED;
         }
         catch( const tao::pq::commit_rolled_back& ) {
         }
         TEST_ASSERT( events == std::vector< std::string >{ "rolled back" } );
         events.clear();
         {
            tao::pq::table_reader reader( c->direct(), "COPY (SELECT 10 / i FROM generate_series(1,0,-1) i) TO STDOUT" );
            TEST_ASSERT( reader.get_row() );
         }
         TEST_ASSERT( events == std::vector< std::string >{ "reader" } );
         try {
            std::rethrow_exception( cleanup_error );
         }
         catch( const tao::pq::division_by_zero& e ) {
            TEST_ASSERT( e.sqlstate == "22012" );
            TEST_ASSERT( e.diagnostics.message_primary );
         }
         TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );
         events.clear();
         {
            tao::pq::table_writer writer( c->direct(), "COPY log_abort FROM STDIN" );
            writer.insert_raw( "invalid\n" );
         }
         TEST_ASSERT( events == std::vector< std::string >{ "writer" } );
         try {
            std::rethrow_exception( cleanup_error );
         }
         catch( const tao::pq::invalid_text_representation& e ) {
            TEST_ASSERT( e.sqlstate == "22P02" );
         }
         TEST_ASSERT( c->execute( "SELECT 42" ).as< int >() == 42 );
         events.clear();
         {
            const auto pl = c->pipeline();
            pl->send( "SELECT 42" );
            TEST_THROWS( pl->finish() );
            TEST_ASSERT( events.empty() );
         }
         TEST_ASSERT( events == std::vector< std::string >{ "invalidated", "pipeline" } );
         try {
            std::rethrow_exception( cleanup_error );
         }
         catch( const std::logic_error& ) {
         }
      }

      const auto timeout = []( auto, auto ) { return tao::pq::poll::status::timeout; };
      events.clear();
      {
         const auto c = pool->connection();
         c->execute( "CREATE TEMP TABLE explicit_abort ( i INTEGER )" );
         tao::pq::table_writer writer( c->direct(), "COPY explicit_abort FROM STDIN" );
         c->set_poll_callback( timeout );
         try {
            writer.abort();
            TEST_FAILED;
         }
         catch( const tao::pq::timeout_reached& ) {
            TEST_ASSERT( !c->is_open() );
         }
         writer.abort();
      }
      TEST_ASSERT( events == std::vector< std::string >{ "timeout", "invalidated" } );
      events.clear();
      try {
         const auto c = pool->connection();
         c->execute( "CREATE TEMP TABLE log_abort ( i INTEGER )" );
         tao::pq::table_writer writer( c->direct(), "COPY log_abort FROM STDIN" );
         c->set_poll_callback( timeout );
         throw std::logic_error( "application failure" );
      }
      catch( const std::logic_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "application failure" );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "timeout", "invalidated", "writer" } );
      try {
         std::rethrow_exception( cleanup_error );
      }
      catch( const tao::pq::timeout_reached& ) {
      }
      events.clear();
      {
         const auto c = pool->connection();
         c->set_poll_callback( timeout );
         try {
            c->execute( "SELECT 42" );
            TEST_FAILED;
         }
         catch( const tao::pq::timeout_reached& ) {
         }
      }
      TEST_ASSERT( events == std::vector< std::string >{ "timeout", "invalidated" } );
      TEST_ASSERT( pool->statistics().idle == 0 );
   }

   void check_interrupted_results( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      std::vector< std::string > events;
      const auto record = [ &events ]( const char* name ) {
         return [ &events, name ]( const auto&... ) { events.emplace_back( name ); };
      };
      auto log = std::make_shared< tao::pq::log >();
      auto& hooks = log->connection;
      hooks.get_result.before = record( "get_result.before" );
      hooks.get_result.result = record( "get_result.result" );
      hooks.poll.before = record( "poll.before" );
      hooks.poll.result = [ & ]( const auto&, auto, auto status ) {
         TEST_ASSERT( status == tao::pq::poll::status::timeout );
         events.emplace_back( "poll.result" );
      };
      hooks.timeout = record( "timeout" );
      hooks.invalidated = record( "invalidated" );
      pool->set_log_handler( log );

      try {
         const auto conn = pool->connection();
         conn->set_poll_callback( []( auto, auto ) { return tao::pq::poll::status::timeout; } );
         conn->execute( "SELECT 1" );
         TEST_FAILED;
      }
      catch( const tao::pq::timeout_reached& ) {
      }
      TEST_ASSERT( events == std::vector< std::string >{ "get_result.before", "poll.before", "poll.result", "timeout", "invalidated" } );

      events.clear();
      try {
         const auto conn = pool->connection();
         conn->set_poll_callback( []( auto, auto ) -> tao::pq::poll::status { throw std::runtime_error( "poll failed" ); } );
         conn->execute( "SELECT 1" );
         TEST_FAILED;
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "poll failed" );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "get_result.before", "poll.before", "invalidated" } );
   }

   void check_poll_budget( const std::shared_ptr< tao::pq::connection_pool >& pool )
   {
      using namespace std::chrono_literals;
      const auto check = [ & ]( std::optional< std::chrono::milliseconds > timeout ) {
         const auto conn = pool->connection();
         if( timeout ) {
            conn->set_timeout( *timeout );
         }
         int attempts = 0;
         int results = 0;
         std::optional< std::chrono::milliseconds > budget;
         auto log = std::make_shared< tao::pq::log >();
         const auto check_interest = [ socket = conn->socket() ]( const tao::pq::socket_interest interest ) {
            TEST_ASSERT( ( interest.socket == socket ) && interest.read && !interest.write );
         };
         log->connection.wait = [ & ]( const auto&, auto interest, auto ) { check_interest( interest ); };
         log->connection.poll.before = [ & ]( const auto&, auto interest, auto ms ) {
            check_interest( interest );
            TEST_ASSERT( ms.has_value() == timeout.has_value() );
            TEST_ASSERT( ( ms <= budget ) || ( attempts == 0 ) );
            budget = ms;
            std::this_thread::sleep_for( 10ms );
         };
         log->connection.poll.result = [ & ]( const auto&, auto interest, const auto status ) {
            check_interest( interest );
            TEST_ASSERT( log.use_count() == 2 );
            TEST_ASSERT( status == ( ( ++results == 1 ) ? tao::pq::poll::status::again : tao::pq::poll::status::timeout ) );
         };
         conn->set_log_handler( log );
         conn->set_poll_callback( [ & ]( auto interest, auto ms ) {
            check_interest( interest );
            if( timeout ) {
               TEST_ASSERT( ms >= 0ms );
               TEST_ASSERT( ( budget <= 10ms ) ? ( ms == 0ms ) : ( ms <= ( *budget - 10ms ) ) );
            }
            else {
               TEST_ASSERT( !budget && !ms );
            }
            budget = ms;
            return ( ++attempts == 1 ) ? tao::pq::poll::status::again : tao::pq::poll::status::timeout;
         } );
         try {
            conn->execute( "SELECT 1" );
            TEST_FAILED;
         }
         catch( const tao::pq::timeout_reached& ) {
         }
         TEST_ASSERT( ( attempts == 2 ) && ( results == 2 ) );
      };
      check( 5s );
      check( 5ms );
      check( 0ms );
      check( std::chrono::milliseconds::min() );
      check( std::nullopt );

      // Simulate two expired polling intervals without waiting for the full deadline.
      const auto conn = pool->connection();
      conn->set_timeout( std::chrono::milliseconds::max() );
      constexpr std::chrono::milliseconds limit( std::numeric_limits< int >::max() );
      int attempts = 0;
      int expired = 0;
      auto log = std::make_shared< tao::pq::log >();
      log->connection.poll.before = [ limit ]( const auto&, auto, auto ms ) { TEST_ASSERT( ms == limit ); };
      log->connection.poll.result = [ & ]( const auto&, auto, auto status ) {
         if( status == tao::pq::poll::status::timeout ) {
            ++expired;
         }
      };
      log->connection.timeout = []( const auto& ) { TEST_FAILED; };
      conn->set_log_handler( log );
      conn->set_poll_callback( [ &, poll = conn->poll_callback() ]( auto interest, auto ms ) {
         TEST_ASSERT( ms == limit );
         if( ++attempts <= 2 ) {
            return tao::pq::poll::status::timeout;
         }
         return poll( interest, 5s );
      } );
      TEST_ASSERT( conn->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( expired == 2 );
      conn->reset_poll_callback();
      conn->reset_log_handler();
   }

   void check_timeout_changes( tao::pq::connection& c )
   {
      using namespace std::chrono_literals;
      // Changing the configured timeout before the first wait must not change this operation.
      for( const bool timed : { false, true } ) {
         if( timed ) {
            c.set_timeout( 1min );
         }
         else {
            c.reset_timeout();
         }
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.get_result.before = [ & ]( const auto&, auto ) {
            if( timed ) {
               c.reset_timeout();
            }
            else {
               c.set_timeout( 1min );
            }
         };
         c.set_log_handler( log );
         bool expect_timeout = timed;
         int polls = 0;
         c.set_poll_callback( [ &, poll = c.poll_callback() ]( auto interest, auto ms ) {
            TEST_ASSERT( expect_timeout ? ( ( ms > 0ms ) && ( ms <= 1min ) ) : !ms );
            ++polls;
            return poll( interest, ms );
         } );
         TEST_ASSERT( c.execute( "SELECT 1" ).as< int >() == 1 );
         TEST_ASSERT( ( polls > 0 ) && ( c.timeout().has_value() != timed ) );
         c.reset_log_handler();
         expect_timeout = !timed;
         polls = 0;
         TEST_ASSERT( c.execute( "SELECT 2" ).as< int >() == 2 );
         TEST_ASSERT( polls > 0 );
         c.reset_poll_callback();
      }
      c.reset_timeout();
   }

   void check_unlimited_start( tao::pq::connection& c )
   {
      using clock = std::chrono::steady_clock;
      // Either timestamp callback alone must capture the start before submission.
      for( const bool wait_only : { false, true } ) {
         const auto log = std::make_shared< tao::pq::log >();
         clock::time_point submission;
         std::optional< clock::time_point > start;
         log->connection.send_query.before = [ & ]( const auto&... ) { submission = clock::now(); };
         const auto observe = [ & ]( const clock::time_point time ) {
            TEST_ASSERT( !start || ( *start == time ) );
            start = time;
         };
         if( wait_only ) {
            log->connection.wait = [ & ]( const auto&, auto, const auto time ) { observe( time ); };
         }
         else {
            log->connection.get_result.before = [ & ]( const auto&, const auto time ) { observe( time ); };
         }
         c.set_log_handler( log );
         const auto before = clock::now();
         TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
         c.reset_log_handler();
         TEST_ASSERT( start && ( before <= *start ) && ( *start <= submission ) );
      }
   }

   void check_shared_deadline( tao::pq::connection& c )
   {
      using clock = std::chrono::steady_clock;
      const auto log = std::make_shared< tao::pq::log >();
      int results = 0;
      log->connection.get_result.before = [ & ]( const auto&, const auto end ) {
         TEST_ASSERT( end == clock::time_point::max() );
         ++results;
      };
      log->connection.send_query.before = [ & ]( const auto&... ) { c.reset_timeout(); };
      c.set_log_handler( log );
      c.set_timeout( std::chrono::milliseconds::max() );
      TEST_ASSERT( c.execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( !c.timeout() && ( results == 2 ) );
      c.reset_log_handler();

      const auto parent = c.transaction();
      const auto child = parent->subtransaction();
      child->send( "SELECT 1" );
      results = 0;
      c.set_timeout( std::chrono::milliseconds::max() );
      c.set_log_handler( log );
      // Drain the pending query, roll back to the savepoint and release it.
      child->rollback();
      TEST_ASSERT( !c.timeout() && ( results == 6 ) );
      c.reset_log_handler();
      parent->rollback();

      results = 0;
      log->connection.get_copy_data.before = [ & ]( const auto& ) { c.reset_timeout(); };
      c.set_log_handler( log );
      c.set_timeout( std::chrono::milliseconds::max() );
      tao::pq::table_reader reader( c.direct(), "COPY (SELECT 1 WHERE FALSE) TO STDOUT" );
      TEST_ASSERT( !c.timeout() && ( results == 1 ) );
      c.set_timeout( std::chrono::milliseconds::max() );
      TEST_ASSERT( !reader.get_row() );
      TEST_ASSERT( !c.timeout() && ( results == 3 ) );
      c.reset_log_handler();
   }

   void check_throwing_logger( const std::shared_ptr< tao::pq::connection >& conn )
   {
      std::vector< std::string > events;
      tao::pq::log config;
      const auto fail = [ &events ]( const char* event ) {
         return [ &events, event ]( const auto&... ) {
            events.emplace_back( event );
            throw std::runtime_error( "logging failed" );
         };
      };
      config.connection.send_query.before = fail( "send" );
      config.connection.send_query.result = fail( "sent" );
      config.connection.send_query_prepared.before = fail( "prepared" );
      config.connection.send_query_prepared.result = fail( "prepared.result" );
      config.connection.get_result.before = fail( "get" );
      config.connection.get_result.result = fail( "got" );
      config.connection.is_busy.result = []( const auto&, int ) { throw 42; };
      conn->set_log_handler( std::make_shared< const tao::pq::log >( config ) );

      TEST_ASSERT( conn->execute( "SELECT 42" ).as< int >() == 42 );
      TEST_ASSERT( events == std::vector< std::string >{ "send", "sent", "get", "got", "get", "got" } );
      const auto log_test = conn->prepare( "log_test", "SELECT 43" );
      events.clear();
      TEST_ASSERT( conn->execute( log_test ).as< int >() == 43 );
      TEST_ASSERT( events == std::vector< std::string >{ "prepared", "prepared.result", "get", "got", "get", "got" } );
      try {
         conn->execute( "SELECT 1 / 0" );
         TEST_FAILED;
      }
      catch( const tao::pq::division_by_zero& ) {
      }

      config.connection.enter_pipeline_mode.before = fail( "enter" );
      config.connection.enter_pipeline_mode.result = fail( "entered" );
      config.connection.send_flush_request.before = fail( "request" );
      config.connection.send_flush_request.result = fail( "requested" );
      config.connection.pipeline_sync.before = fail( "sync" );
      config.connection.pipeline_sync.result = fail( "synced" );
      config.connection.exit_pipeline_mode.before = fail( "exit" );
      config.connection.exit_pipeline_mode.result = fail( "exited" );
      conn->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      events.clear();
      {
         const auto pl = conn->pipeline();
         pl->send_flush_request();
         pl->sync();
         pl->consume_sync();
      }
      TEST_ASSERT( events == std::vector< std::string >{ "enter", "entered", "request", "requested", "sync", "synced", "get", "got", "exit", "exited" } );
      TEST_ASSERT( conn->is_open() );
      TEST_ASSERT( conn->pipeline_status() == tao::pq::pipeline_status::off );

      int polls = 0;
      config.connection.wait = fail( "wait" );
      config.connection.flush.before = fail( "flush" );
      config.connection.flush.result = fail( "flushed" );
      config.connection.poll.before = fail( "poll" );
      config.connection.poll.result = [ &polls ]( auto&, auto, auto ) {
         ++polls;
         throw std::runtime_error( "poll logging failed" );
      };
      config.connection.consume_input.before = fail( "consume" );
      config.connection.consume_input.result = fail( "consumed" );
      conn->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      TEST_ASSERT( conn->execute( "SELECT 1" ).as< int >() == 1 );
      TEST_ASSERT( polls > 0 );

      bool rollback_failed = false;
      config.transaction.destructor_rollback_failed = [ &rollback_failed ]( auto& ) {
         rollback_failed = ( std::current_exception() != nullptr );
         throw std::runtime_error( "rollback logging failed" );
      };
      conn->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      {
         const auto tr = conn->transaction();
         try {
            // Remove the savepoint so the destructor's ROLLBACK TO fails.
            const auto child = tr->subtransaction();
            child->execute( "ROLLBACK" );
            child->execute( "BEGIN" );
            throw std::logic_error( "application failure" );
         }
         catch( const std::logic_error& e ) {
            TEST_ASSERT( std::string_view( e.what() ) == "application failure" );
         }
         TEST_ASSERT( rollback_failed );
         TEST_ASSERT( !conn->is_open() );
      }
      conn->reset_log_handler();
   }

   void log_parameters( std::ostream& out, int n, const char* const values[], const int lengths[], const int formats[] )
   {
      for( int i = 0; i != n; ++i ) {
         out << "  parameter[" << i << "]=";
         if( values[ i ] == nullptr ) {
            out << "NULL";
         }
         else if( formats[ i ] == 0 ) {
            out << std::quoted( values[ i ] );
         }
         else if( formats[ i ] == 0x10000 ) {
            out << std::quoted( std::string_view( values[ i ], static_cast< std::size_t >( lengths[ i ] ) ) );
         }
         else {
            out << "<binary, " << lengths[ i ] << " bytes>";
         }
         out << '\n';
      }
   }

   void set_query_logging( tao::pq::log& log, std::ostream& out )
   {
      log.connection.send_query.before = [ &out ]( const tao::pq::connection& c, const char* s, int n, const Oid[], const char* const values[], const int lengths[], const int formats[] ) {
         out << std::format( "send_query(connection={}, statement={}, n_params={})", static_cast< const void* >( &c ), s, n ) << '\n';
         log_parameters( out, n, values, lengths, formats );
      };
      log.connection.send_query_prepared.before = [ &out ]( const tao::pq::connection& c, const char* s, int n, const char* const values[], const int lengths[], const int formats[] ) {
         out << std::format( "send_query_prepared(connection={}, statement={}, n_params={})", static_cast< const void* >( &c ), s, n ) << '\n';
         log_parameters( out, n, values, lengths, formats );
      };
   }

   void check_parameter_logging( const std::shared_ptr< tao::pq::connection >& conn )
   {
      std::ostringstream out;
      const auto log = std::make_shared< tao::pq::log >();
      set_query_logging( *log, out );
      conn->set_log_handler( log );

      const char* sql = "SELECT $1::text, $2::text, $3::bytea, $4::text, $5::bytea, $6::text, $7::bytea, $8::bytea";
      const auto parameter_query = conn->prepare( "log_parameters", sql );
      const char bytes[] = { 'a', '\0', 'b' };
      const char text[] = { 'x', 'y' };
      const auto check = [ & ]( const auto& statement, std::string_view prefix ) {
         out.str( "" );
         // clang-format off
         conn->execute( statement,
                        tao::pq::null,
                        "NULL",
                        tao::pq::to_binary_view( bytes ),
                        std::string_view( text, 2 ),
                        tao::pq::to_binary_view( bytes, 0 ),
                        std::optional< std::string >(),
                        tao::pq::binary_parameter( bytes ),
                        tao::pq::binary_parameter( tao::pq::binary_view{} ) );
         // clang-format on
         const auto output = out.str();
         TEST_ASSERT( output.starts_with( prefix ) );
         TEST_ASSERT( output.ends_with( "  parameter[0]=NULL\n"
                                        "  parameter[1]=\"NULL\"\n"
                                        "  parameter[2]=\"\\\\x610062\"\n"
                                        "  parameter[3]=\"xy\"\n"
                                        "  parameter[4]=\"\\\\x\"\n"
                                        "  parameter[5]=NULL\n"
                                        "  parameter[6]=<binary, 3 bytes>\n"
                                        "  parameter[7]=<binary, 0 bytes>\n" ) );
      };
      check( sql, "send_query(" );
      check( parameter_query, "send_query_prepared(" );
      conn->reset_log_handler();
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();
      check_failure_events( tao::pq::connection_pool::create( connection_string ) );
      check_poll_budget( tao::pq::connection_pool::create( connection_string ) );
      check_timeout_changes( *tao::pq::connection::create( connection_string ) );
      check_unlimited_start( *tao::pq::connection::create( connection_string ) );
      check_shared_deadline( *tao::pq::connection::create( connection_string ) );
      check_interrupted_results( tao::pq::connection_pool::create( connection_string ) );
      check_recursive_logging( tao::pq::connection_pool::create( connection_string ) );

      const auto conn = tao::pq::connection::create( connection_string );
      check_log_operation( conn );
      check_is_busy_logging( *conn );
      check_log_dispatch( *conn );
      check_parameter_logging( conn );
      check_connection_logger( *conn );
      check_pool_logger_snapshot( *tao::pq::connection_pool::create( connection_string ) );
      check_connection_events( conn );
      check_copy_events( conn );
      check_throwing_logger( tao::pq::connection::create( connection_string ) );

      const auto log = std::make_shared< tao::pq::log >();

      set_query_logging( *log, std::cout );
      log->connection.send_query.result = []( const tao::pq::connection& c, int r ) {
         std::cout << std::format( "send_query(connection={}) -> {}", static_cast< const void* >( &c ), r ) << '\n';
      };
      log->connection.send_query_prepared.result = []( const tao::pq::connection& c, int r ) {
         std::cout << std::format( "send_query_prepared(connection={}) -> {}", static_cast< const void* >( &c ), r ) << '\n';
      };
      log->connection.wait = []( const tao::pq::connection& c, tao::pq::socket_interest interest, std::chrono::steady_clock::time_point e ) {
         std::cout << std::format( "wait(connection={}, wait_for_write={}, timeout={} ms)", static_cast< const void* >( &c ), interest.write, to_millis( e ) ) << '\n';
      };
      log->connection.poll.before = []( const tao::pq::connection& c, tao::pq::socket_interest interest, std::optional< std::chrono::milliseconds > timeout ) {
         std::cout << std::format( "poll(connection={},socket={}, wait_for_write={}, timeout={})", static_cast< const void* >( &c ), interest.socket, interest.write, timeout ? std::format( "{} ms", timeout->count() ) : "unlimited" ) << '\n';
      };
      log->connection.poll.result = []( const tao::pq::connection& c, tao::pq::socket_interest interest, tao::pq::poll::status r ) {
         std::cout << std::format( "poll(connection={},socket={}) -> {}", static_cast< const void* >( &c ), interest.socket, r ) << '\n';
      };
      log->connection.is_busy.result = []( const tao::pq::connection& c, int r ) {
         std::cout << std::format( "is_busy(connection={}) -> {}", static_cast< const void* >( &c ), r ) << '\n';
      };
      log->connection.consume_input.before = []( const tao::pq::connection& c ) {
         std::cout << std::format( "consume_input(connection={})", static_cast< const void* >( &c ) ) << '\n';
      };
      log->connection.consume_input.result = []( const tao::pq::connection& c, int r ) {
         std::cout << std::format( "consume_input(connection={}) -> {}", static_cast< const void* >( &c ), r ) << '\n';
      };
      log->connection.flush.before = []( const tao::pq::connection& c ) {
         std::cout << std::format( "flush(connection={})", static_cast< const void* >( &c ) ) << '\n';
      };
      log->connection.flush.result = []( const tao::pq::connection& c, int r ) {
         std::cout << std::format( "flush(connection={}) -> {}", static_cast< const void* >( &c ), r ) << '\n';
      };
      log->connection.get_result.before = []( const tao::pq::connection& c, std::chrono::steady_clock::time_point e ) {
         std::cout << std::format( "get_result(connection={}, timeout={} ms)", static_cast< const void* >( &c ), to_millis( e ) ) << '\n';
      };
      log->connection.get_result.result = []( const tao::pq::connection& c, const PGresult* r ) {
         std::cout << std::format( "get_result(connection={}) -> {}", static_cast< const void* >( &c ), static_cast< const void* >( r ) ) << '\n';
         if( r != nullptr ) {
            const auto st = PQresultStatus( r );
            std::cout << std::format( "  status={}", PQresStatus( st ) ) << '\n';
            const auto cols = PQnfields( r );
            if( cols != 0 ) {
               std::cout << std::format( "  columns={}, rows={}", cols, PQntuples( r ) ) << '\n';
            }
         }
      };

      conn->set_log_handler( log );

      conn->execute( "DROP TABLE IF EXISTS tao_log_example" );
      conn->execute( "CREATE TABLE tao_log_example ( name TEXT PRIMARY KEY, age INTEGER NOT NULL )" );

      const auto insert_user = conn->prepare( "insert_user", "INSERT INTO tao_log_example ( name, age ) VALUES ( $1, $2 )" );

      {
         const auto tr = conn->transaction();

         const auto insert = [ &tr, &insert_user ]( const char* name, int age ) {
            const auto result = tr->execute( insert_user, name, age );
            std::cout << std::format( "  rows_affected={}", result.rows_affected() ) << '\n';
         };
         insert( "Morgan", 42 );
         insert( "Tom", 41 );
         insert( "Jerry", 29 );

         tr->commit();
      }

      const auto users = conn->execute( "SELECT name, age FROM tao_log_example WHERE age >= $1", 40 );

      for( const auto row : users ) {
         std::cout << row[ "name" ].as< std::string >() << " is "
                   << row[ "age" ].as< unsigned >() << " years old.\n";
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
