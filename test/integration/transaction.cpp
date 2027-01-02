// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/attempt.hpp"
#include "utils/expect.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <concepts>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   static_assert( !std::constructible_from< tao::pq::transaction, const std::shared_ptr< tao::pq::connection >& > );
   static_assert( !std::default_initializable< tao::pq::transaction > );
   static_assert( !std::is_abstract_v< tao::pq::transaction > );
   static_assert( std::is_final_v< tao::pq::transaction > );
   static_assert( std::is_final_v< tao::pq::pipeline > );
   static_assert( std::destructible< tao::pq::transaction > && std::destructible< tao::pq::pipeline > );

   static_assert( std::derived_from< tao::pq::commit_rolled_back, tao::pq::error > );
   static_assert( !std::derived_from< tao::pq::commit_rolled_back, tao::pq::sql_error > );

   template< typename T >
   void check_handle( const std::shared_ptr< T >& handle )
   {
      using namespace tao::pq;
      static_assert( !std::is_convertible_v< T*, internal::query_state* > );
      static_assert( !std::is_polymorphic_v< T > );
      static_assert( !std::is_copy_constructible_v< T > && !std::is_move_constructible_v< T > );
      static_assert( !std::is_copy_assignable_v< T > && !std::is_move_assignable_v< T > );

      static_assert( requires( T& t, const T& source ) {
         { source.connection() } noexcept -> std::same_as< std::shared_ptr< connection > >;
         { t.send( std::string{} ) } -> std::same_as< void >;
         { t.get_result() } -> std::same_as< result >;
         { t.set_chunk_mode( stream_options{} ) } -> std::same_as< void >;
      } );
      static_assert( !requires( T& t ) { t.set_chunk_mode( 2 ); } );
      static_assert( !requires( T& t ) { t.set_chunk_mode( true ); } );

      const auto& owner = *handle;
      static_assert( std::same_as< decltype( handle->shared_from_this() ), std::shared_ptr< T > > );
      static_assert( std::same_as< decltype( handle->weak_from_this() ), std::weak_ptr< T > > );
      static_assert( std::same_as< decltype( owner.shared_from_this() ), std::shared_ptr< const T > > );
      static_assert( std::same_as< decltype( owner.weak_from_this() ), std::weak_ptr< const T > > );
      TEST_ASSERT( handle->shared_from_this() == handle );
      TEST_ASSERT( handle->weak_from_this().lock() == handle );
      TEST_ASSERT( owner.shared_from_this() == handle );
      TEST_ASSERT( owner.weak_from_this().lock() == handle );
   }

   void check_connection_ownership( const std::shared_ptr< tao::pq::connection >& c )
   {
      const auto direct = c->direct()->connection();
      TEST_ASSERT( ( direct == c ) && direct->is_idle() );

      const auto tr = c->transaction();
      check_handle( tr );
      const auto saved = tr->connection();
      const auto child = tr->subtransaction();
      const auto nested = child->connection();
      child->rollback();
      TEST_ASSERT( !child->connection() && ( nested == c ) );

      const auto pl = tr->pipeline();
      check_handle( pl );
      const auto pipelined = pl->connection();
      pl->finish();
      TEST_ASSERT( !pl->connection() && ( pipelined == c ) );
      tr->commit();
      TEST_ASSERT( !tr->connection() && ( saved == c ) );
      TEST_ASSERT( saved->execute( "SELECT 42" ).as< int >() == 42 );
   }

   template< typename Connection, typename Transaction >
   void check_nested( const std::shared_ptr< Connection >& connection, const std::shared_ptr< Transaction >& tr )
   {
      TEST_THROWS( connection->direct() );
      TEST_THROWS( connection->transaction() );
      TEST_EXECUTE( tr->execute( "SELECT 42" ) );
      {
         const auto tr2 = tr->subtransaction();
         TEST_THROWS( tr->commit() );
         TEST_THROWS( connection->direct() );
         TEST_THROWS( tr->subtransaction() );
         tr2->require_database_transaction();
         TEST_EXECUTE( tr2->execute( "SELECT 42" ) );
         {
            const auto tr3 = tr2->subtransaction();
            TEST_THROWS( tr2->rollback() );
            TEST_THROWS( tr->execute( "SELECT 42" ) );
            TEST_THROWS( tr2->subtransaction() );
            TEST_EXECUTE( tr3->execute( "SELECT 42" ) );
            TEST_THROWS( tr2->execute( "SELECT 42" ) );
            TEST_EXECUTE( tr3->commit() );
            TEST_THROWS( tr3->execute( "SELECT 42" ) );
         }
         TEST_THROWS( tr->execute( "SELECT 42" ) );
         TEST_EXECUTE( tr2->commit() );
         TEST_THROWS( tr2->execute( "SELECT 42" ) );
         TEST_THROWS( tr2->subtransaction() );
         TEST_EXECUTE( std::ignore = tr->subtransaction() );
      }
      tr->execute( "SELECT 42" );
      {
         const auto tr2 = tr->subtransaction();
         TEST_EXECUTE( tr2->execute( "SELECT 42" ) );
         TEST_THROWS( tr->execute( "SELECT 42" ) );
         TEST_EXECUTE( tr2->rollback() );
         TEST_THROWS( tr2->execute( "SELECT 42" ) );
      }
      TEST_EXECUTE( tr->execute( "SELECT 42" ) );
      TEST_EXECUTE( tr->commit() );
      TEST_THROWS( tr->commit() );
      TEST_THROWS( tr->rollback() );
      TEST_THROWS( tr->execute( "SELECT 42" ) );
      TEST_EXECUTE( std::ignore = connection->direct() );
      TEST_EXECUTE( std::ignore = connection->transaction() );
   }

   void check_top_level_commands( tao::pq::connection& c )
   {
      std::vector< std::string > commands;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         commands.emplace_back( sql );
      };
      c.set_log_handler( log );
      for( const bool with_parent : { false, true } ) {
         commands.clear();
         const auto direct = with_parent ? c.direct() : nullptr;
         const auto start = [ & ] { return direct ? direct->subtransaction() : c.transaction(); };
         start()->commit();
         start()->rollback();
         start().reset();
         if( direct ) {
            direct->commit();
         }
         TEST_ASSERT( c.is_idle() );
         TEST_ASSERT( commands == std::vector< std::string >{ "START TRANSACTION", "COMMIT TRANSACTION", "START TRANSACTION", "ROLLBACK TRANSACTION", "START TRANSACTION", "ROLLBACK TRANSACTION" } );
      }
      commands.clear();
      c.transaction( { .isolation = tao::pq::isolation_level::serializable, .access = tao::pq::access_mode::read_only, .deferrable = true } )->commit();
      c.transaction( { .deferrable = false } )->commit();
      TEST_ASSERT( commands == std::vector< std::string >{ "START TRANSACTION ISOLATION LEVEL SERIALIZABLE READ ONLY DEFERRABLE", "COMMIT TRANSACTION", "START TRANSACTION NOT DEFERRABLE", "COMMIT TRANSACTION" } );
      c.reset_log_handler();
   }

   void check_savepoint_names( const std::string& connection_string )
   {
      std::vector< std::string > commands;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         if( sql.contains( "SAVEPOINT" ) ) {
            commands.emplace_back( sql );
         }
      };
      const auto pool = tao::pq::connection_pool::create( connection_string );
      pool->set_log_handler( log );
      {
         const auto parent = pool->connection()->transaction();
         const auto outer = parent->subtransaction();
         outer->subtransaction()->commit();
         outer->subtransaction()->rollback();
         outer->commit();
         parent->commit();
      }
      // Borrow the same connection again, then create an independent connection.
      const auto first = pool->connection();
      const auto second = pool->connection();
      first->transaction()->subtransaction()->commit();
      second->transaction()->subtransaction()->commit();

      const std::vector< std::string > expected{
         "SAVEPOINT \"TAOPQ_1\"",
         "SAVEPOINT \"TAOPQ_2\"",
         "RELEASE SAVEPOINT \"TAOPQ_2\"",
         "SAVEPOINT \"TAOPQ_3\"",
         "ROLLBACK TO SAVEPOINT \"TAOPQ_3\"",
         "RELEASE SAVEPOINT \"TAOPQ_3\"",
         "RELEASE SAVEPOINT \"TAOPQ_1\"",
         "SAVEPOINT \"TAOPQ_4\"",
         "RELEASE SAVEPOINT \"TAOPQ_4\"",
         "SAVEPOINT \"TAOPQ_1\"",
         "RELEASE SAVEPOINT \"TAOPQ_1\""
      };
      TEST_ASSERT( commands == expected );
   }

   void check_savepoint_lifetime( const std::shared_ptr< tao::pq::connection >& connection )
   {
      const auto parent = connection->transaction();
      std::vector< std::string > commands;
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
         if( sql.starts_with( "SAVEPOINT " ) || sql.starts_with( "ROLLBACK TO " ) || sql.starts_with( "RELEASE " ) ) {
            commands.emplace_back( sql );
         }
      };
      connection->set_log_handler( log );

      const auto outer = parent->subtransaction();
      TEST_ASSERT( commands.size() == 1 );
      const auto outer_savepoint = commands.front();
      for( int i = 0; i < 4; ++i ) {
         commands.clear();
         {
            const auto inner = outer->subtransaction();
            inner->execute( "INSERT INTO tao_transaction_test VALUES ( 42 )" );
            TEST_THROWS( inner->execute( "SELECT 1 / 0" ) );
            if( ( i % 2 ) == 0 ) {
               inner->rollback();
            }
         }
         TEST_ASSERT( commands.size() == 3 );
         TEST_ASSERT( commands[ 0 ] != outer_savepoint );
         TEST_ASSERT( commands[ 1 ] == ( "ROLLBACK TO " + commands[ 0 ] ) );
         TEST_ASSERT( commands[ 2 ] == ( "RELEASE " + commands[ 0 ] ) );
         TEST_ASSERT( outer->execute( "SELECT * FROM tao_transaction_test" ).empty() );
      }

      commands.clear();
      outer->rollback();
      TEST_ASSERT( commands == std::vector< std::string >{ "ROLLBACK TO " + outer_savepoint, "RELEASE " + outer_savepoint } );
      commands.clear();
      parent->subtransaction()->commit();
      TEST_ASSERT( commands.size() == 2 );
      TEST_ASSERT( commands[ 1 ] == ( "RELEASE " + commands[ 0 ] ) );
      connection->reset_log_handler();

      // Check the server's state independently of the logged statements.
      TEST_ASSERT( parent->execute( "SELECT 42" ).as< int >() == 42 );
      try {
         parent->execute( "ROLLBACK TO " + outer_savepoint );
         TEST_FAILED;
      }
      catch( const tao::pq::invalid_savepoint_specification& ) {
      }
      parent->rollback();
   }

   void check_savepoint_failures( const std::string& connection_string )
   {
      for( const bool fail_release : { false, true } ) {
         const auto connection = tao::pq::connection::create( connection_string );
         const auto parent = connection->transaction();
         const auto child = parent->subtransaction();
         if( !fail_release ) {
            // Remove the savepoint behind the child's back.
            child->execute( "ROLLBACK" );
            child->execute( "BEGIN" );
         }
         bool releasing = false;
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.send_query.before = [ & ]( const auto&, std::string_view sql, const auto&... ) {
            releasing = sql.starts_with( "RELEASE SAVEPOINT " );
         };
         connection->set_log_handler( log );
         connection->set_poll_callback( [ &, poll = connection->poll_callback() ]( auto interest, auto timeout ) {
            if( releasing ) {
               throw std::runtime_error( "release poll failed" );
            }
            return poll( interest, timeout );
         } );
         try {
            child->rollback();
            TEST_FAILED;
         }
         catch( const tao::pq::invalid_savepoint_specification& ) {
            TEST_ASSERT( !fail_release );
         }
         catch( const std::runtime_error& e ) {
            TEST_ASSERT( fail_release && ( std::string_view( e.what() ) == "release poll failed" ) );
         }
         TEST_ASSERT( releasing == fail_release );
         TEST_ASSERT( !connection->is_open() );
         TEST_ASSERT( !child->connection() );
      }
   }

   void expect_logic_error( const std::string_view detail, const auto& operation )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const std::logic_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ).contains( detail ) );
      }
   }

   void check_control_preconditions( tao::pq::connection& c )
   {
      c.execute( "BEGIN" );
      expect_logic_error( "database transaction is already active", [ & ] { std::ignore = c.transaction(); } );
      expect_logic_error( "database transaction is already active", [ & ] { std::ignore = c.transaction_start(); } );
      const auto direct = c.direct();
      expect_logic_error( "database transaction", [ & ] { direct->require_database_transaction(); } );
      expect_logic_error( "current direct transaction", [ & ] { c.execute( "SELECT 1" ); } );
      expect_logic_error( "database transaction is already active", [ & ] { std::ignore = direct->subtransaction(); } );
      TEST_ASSERT( c.transaction_status() == tao::pq::transaction_status::in_transaction );
      direct->execute( "ROLLBACK" );
      expect_logic_error( "database transaction", [ & ] { direct->require_database_transaction(); } );
      direct->send( "SELECT 42" );
      expect_logic_error( "results are pending", [ & ] { std::ignore = direct->subtransaction(); } );
      TEST_ASSERT( direct->get_result().as< int >() == 42 );
      direct->commit();
      expect_logic_error( "transaction is already finished", [ & ] { direct->commit(); } );

      const auto parent = c.transaction();
      expect_logic_error( "current database transaction", [ & ] { std::ignore = c.direct(); } );
      {
         auto start = parent->subtransaction_start();
         expect_logic_error( "nonblocking transaction operation", [ & ] { std::ignore = c.direct(); } );
         expect_logic_error( "current savepoint", [ & ] { parent->rollback(); } );
         tao::pq::internal::complete_attempt( start )->rollback();
      }

      const auto pipeline = parent->pipeline();
      expect_logic_error( "current pipeline", [ & ] { std::ignore = parent->subtransaction(); } );
      expect_logic_error( "current pipeline", [ & ] { parent->require_database_transaction(); } );
      expect_logic_error( "current pipeline", [ & ] { parent->commit(); } );
      expect_logic_error( "current pipeline", [ & ] { parent->rollback(); } );
      expect_logic_error( "current pipeline", [ & ] { std::ignore = c.transaction(); } );
      expect_logic_error( "current pipeline", [ & ] { std::ignore = c.transaction_start(); } );
      pipeline->finish();
      expect_logic_error( "pipeline is already finished", [ & ] { pipeline->sync(); } );

      tao::pq::table_reader reader( parent, "COPY (SELECT 42) TO STDOUT" );
      expect_logic_error( "current COPY transfer", [ & ] { parent->require_database_transaction(); } );
      expect_logic_error( "current COPY transfer", [ & ] { parent->rollback(); } );
      TEST_ASSERT( reader.as_container< std::vector< int > >() == std::vector< int >{ 42 } );

      auto query = parent->execute_start( "SELECT 42" );
      expect_logic_error( "nonblocking query", [ & ] { parent->require_database_transaction(); } );
      TEST_ASSERT( tao::pq::internal::complete_attempt( query ).as< int >() == 42 );

      parent->send( "SELECT 42" );
      expect_logic_error( "results are pending", [ & ] { parent->require_database_transaction(); } );
      expect_logic_error( "savepoint because results are pending", [ & ] { std::ignore = parent->subtransaction(); } );
      expect_logic_error( "results are pending", [ & ] { std::ignore = parent->subtransaction_start(); } );
      TEST_ASSERT( parent->get_result().as< int >() == 42 );
      parent->execute( "CREATE TEMP TABLE saved_changes (n integer)" );
      parent->execute( "INSERT INTO saved_changes VALUES (1)" );
      for( const bool explicit_rollback : { true, false } ) {
         const auto child = parent->subtransaction();
         expect_logic_error( "current savepoint", [ & ] { parent->require_database_transaction(); } );
         child->execute( "INSERT INTO saved_changes VALUES (2)" );
         tao::pq::internal::expect< tao::pq::division_by_zero >( [ & ] { child->execute( "SELECT 1 / 0" ); } );
         const auto log = std::make_shared< tao::pq::log >();
         log->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
         c.set_log_handler( log );
         expect_logic_error( "savepoint because the database transaction is aborted", [ & ] { std::ignore = child->subtransaction(); } );
         expect_logic_error( "current savepoint", [ & ] { std::ignore = c.transaction(); } );
         expect_logic_error( "aborted", [ & ] { child->require_database_transaction(); } );
         expect_logic_error( "aborted savepoint", [ & ] { child->commit(); } );
         expect_logic_error( "current savepoint", [ & ] { parent->commit(); } );
         c.reset_log_handler();
         TEST_ASSERT( child->connection() && ( c.transaction_status() == tao::pq::transaction_status::error ) );
         if( explicit_rollback ) {
            child->rollback();
         }
      }
      parent->require_database_transaction();
      parent->commit();
      expect_logic_error( "already finished", [ & ] { parent->require_database_transaction(); } );
      TEST_ASSERT( c.execute( "SELECT n FROM saved_changes" ).as< int >() == 1 );

      const auto ended = c.transaction();
      ended->execute( "ROLLBACK" );
      expect_logic_error( "no database transaction is active", [ & ] { ended->require_database_transaction(); } );
      expect_logic_error( "no database transaction is active", [ & ] { std::ignore = ended->subtransaction(); } );
      TEST_ASSERT( c.is_idle() );
   }

   void check_transaction_options( tao::pq::connection& c )
   {
      using namespace tao::pq;
      const auto check_isolation = [ & ]( const isolation_level level, const std::string_view expected ) {
         const auto tr = c.transaction( { .isolation = level } );
         TEST_ASSERT( tr->execute( "SHOW transaction_isolation" ).as< std::string >() == expected );
         tr->commit();
      };
      check_isolation( isolation_level::serializable, "serializable" );
      check_isolation( isolation_level::repeatable_read, "repeatable read" );
      check_isolation( isolation_level::read_committed, "read committed" );
      check_isolation( isolation_level::read_uncommitted, "read uncommitted" );

      const auto check = [ & ]( const transaction_options options, const std::string_view expected ) {
         const auto tr = c.transaction( options );
         TEST_ASSERT( tr->execute( "SHOW transaction_deferrable" ).as< std::string >() == expected );
         tr->commit();
      };
      c.execute( "SET default_transaction_deferrable = on" );
      check( {}, "on" );
      check( { .deferrable = false }, "off" );
      check( { .access = access_mode::read_write }, "on" );
      c.execute( "SET default_transaction_deferrable = off" );
      check( {}, "off" );
      check( { .deferrable = true }, "on" );
      c.execute( "RESET default_transaction_deferrable" );
   }

   void check_invalid_options( tao::pq::connection& c )
   {
      const auto log = std::make_shared< tao::pq::log >();
      log->connection.send_query.before = []( const auto&... ) { TEST_FAILED; };
      c.set_log_handler( log );
      const auto reject = [ & ]( const auto& start ) {
         try {
            start();
            TEST_FAILED;
         }
         catch( const std::invalid_argument& ) {
            TEST_ASSERT( c.is_idle() );
            TEST_ASSERT( c.transaction_status() == tao::pq::transaction_status::idle );
         }
      };
      constexpr auto isolation = static_cast< tao::pq::isolation_level >( 255 );
      constexpr auto access = static_cast< tao::pq::access_mode >( 255 );
      reject( [ & ] { std::ignore = c.transaction( { .isolation = isolation } ); } );
      reject( [ & ] { std::ignore = c.transaction( { .access = access } ); } );
      reject( [ & ] { std::ignore = c.transaction_start( { .isolation = isolation } ); } );
      reject( [ & ] { std::ignore = c.transaction_start( { .access = access } ); } );
      reject( [ & ] { c.retry_transaction( []( const auto& ) { TEST_FAILED; }, { .transaction = { .access = access } } ); } );
      c.reset_log_handler();
      c.transaction()->commit();
   }

   void check_control_failures( const std::string& info )
   {
      const auto pool = tao::pq::connection_pool::create( info );
      struct poll_failure
      {};
      const auto fail = []( const auto& c, const auto& operation ) {
         c->set_poll_callback( []( auto, auto ) -> tao::pq::poll::status { throw poll_failure{}; } );
         try {
            operation();
            TEST_FAILED;
         }
         catch( const poll_failure& ) {
         }
         TEST_ASSERT( !c->is_open() );
      };
      {
         const auto c = pool->connection();
         fail( c, [ & ] { std::ignore = c->transaction(); } );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
      {
         const auto c = pool->connection();
         const auto tr = c->transaction();
         tr->send( "SELECT 42" );
         fail( c, [ & ] { tr->rollback(); } );
         TEST_ASSERT( !tr->connection() );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
      for( const bool direct : { false, true } ) {
         {
            const auto c = pool->connection();
            const auto parent = direct ? c->direct() : c->transaction();
            fail( c, [ & ] { std::ignore = parent->subtransaction(); } );
            TEST_ASSERT( parent->connection() == c );
            // The parent is current again, but the closed connection cannot be reused.
            try {
               std::ignore = parent->subtransaction();
               TEST_FAILED;
            }
            catch( const tao::pq::connection_error& ) {
            }
         }
         TEST_ASSERT( pool->statistics().idle == 0 );
         {
            const auto c = pool->connection();
            const auto tr = direct ? c->direct()->subtransaction() : c->transaction();
            fail( c, [ & ] { tr->rollback(); } );
            TEST_ASSERT( !tr->connection() );
         }
         TEST_ASSERT( pool->statistics().idle == 0 );
      }
      {
         const auto c = pool->connection();
         const auto parent = c->transaction();
         const auto child = parent->subtransaction();
         fail( c, [ & ] { child->commit(); } );
         TEST_ASSERT( !child->connection() );
         TEST_THROWS( parent->commit() );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
      {
         const auto c = pool->connection();
         const auto parent = c->transaction();
         const auto child = parent->subtransaction();
         // Replace the server transaction so RELEASE receives a real SQL error.
         child->execute( "ROLLBACK" );
         child->execute( "BEGIN" );
         try {
            child->commit();
            TEST_FAILED;
         }
         catch( const tao::pq::invalid_savepoint_specification& e ) {
            TEST_ASSERT( e.sqlstate == "3B001" );
         }
         TEST_ASSERT( !child->connection() && !c->is_open() );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
   }

   void check_control_response( const std::string& info )
   {
      enum class fault
      {
         missing,
         tuples,
         extra,
         wrong_state
      };
      for( const auto failure : { fault::missing, fault::tuples, fault::extra, fault::wrong_state } ) {
         const auto c = tao::pq::connection::create( info );
         const auto log = std::make_shared< tao::pq::log >();
         bool injected = false;
         if( ( failure == fault::missing ) || ( failure == fault::tuples ) ) {
            log->connection.send_query.result = [ & ]( const auto&, int sent ) {
               TEST_ASSERT( sent == 1 );
               auto* raw = c->underlying_raw_ptr();
               PQclear( PQgetResult( raw ) );
               TEST_ASSERT( PQgetResult( raw ) == nullptr );
               if( failure == fault::tuples ) {
                  TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
               }
               injected = true;
            };
         }
         else {
            log->connection.get_result.result = [ & ]( const auto&, const PGresult* result ) {
               if( !injected && result ) {
                  TEST_ASSERT( PQresultStatus( result ) == PGRES_COMMAND_OK );
                  auto* raw = c->underlying_raw_ptr();
                  TEST_ASSERT( PQgetResult( raw ) == nullptr );
                  if( failure == fault::extra ) {
                     TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
                  }
                  else {
                     PQclear( PQexec( raw, "ROLLBACK" ) );
                     TEST_ASSERT( c->is_idle() );
                  }
                  injected = true;
               }
            };
         }
         c->set_log_handler( log );
         try {
            std::ignore = c->transaction();
            TEST_FAILED;
         }
         catch( const tao::pq::error& ) {
         }
         TEST_ASSERT( injected && !c->is_open() );
      }
   }

   void check_aborted_commit( const std::shared_ptr< tao::pq::transaction >& tr )
   {
      tr->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" );
      TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
      try {
         tr->commit();
         TEST_FAILED;
      }
      catch( const tao::pq::commit_rolled_back& ) {
      }
      TEST_ASSERT( !tr->connection() );
      TEST_THROWS( tr->execute( "SELECT 42" ) );
   }

   void check_rejected_copy( const std::shared_ptr< tao::pq::transaction >& tr )
   {
      try {
         tao::pq::table_reader reader( tr, "COPY tao_transaction_test TO STDOUT" );
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
      }
      try {
         tao::pq::table_writer writer( tr, "COPY tao_transaction_test FROM STDIN" );
         TEST_FAILED;
      }
      catch( const std::logic_error& ) {
      }
   }

   void check_abandoned_stream( const std::shared_ptr< tao::pq::connection >& connection, const tao::pq::stream_options options )
   {
      const auto start = [ & ]( const auto& tr ) {
         tr->execute( "INSERT INTO tao_transaction_test VALUES ( 42 )" );
         tr->send( "SELECT generate_series(1, 5)" );
         tr->set_chunk_mode( options );
         const auto rows = tr->get_result();
         TEST_ASSERT( ( rows.size() > 0 ) && ( rows.size() < 5 ) );
      };
      {
         const auto tr = connection->transaction();
         start( tr );
      }
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).empty() );

      const auto parent = connection->transaction();
      parent->execute( "INSERT INTO tao_transaction_test VALUES ( 7 )" );
      {
         const auto child = parent->subtransaction();
         start( child );
      }
      parent->commit();
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).as< int >() == 7 );
      connection->execute( "DELETE FROM tao_transaction_test" );

      const auto tr = connection->direct()->subtransaction();
      start( tr );
      TEST_THROWS( tr->commit() );
      tr->rollback();
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( tr->connection() == nullptr );
   }

   void run()
   {
      const auto connection_string = tao::pq::internal::test_database();
      const auto connection = tao::pq::connection::create( connection_string );
      check_connection_ownership( connection );
      check_top_level_commands( *connection );

      {
         const auto child = connection->direct()->subtransaction();
         child->commit();
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }
      {
         const auto child = connection->transaction()->subtransaction();
         child->rollback();
         TEST_ASSERT( connection->is_idle() );
         TEST_ASSERT( connection->execute( "SELECT 42" ).as< int >() == 42 );
      }
      {
         const auto pool = tao::pq::connection_pool::create( connection_string );
         const auto child = pool->connection()->direct()->subtransaction();
         TEST_ASSERT( pool->statistics().borrowed == 1 );
         child->commit();
         const auto returned = pool->statistics();
         TEST_ASSERT( ( returned.idle == 1 ) && ( returned.borrowed == 0 ) );
      }

      connection->execute( "DROP TABLE IF EXISTS tao_transaction_test" );
      connection->execute( "CREATE TABLE tao_transaction_test ( a INTEGER PRIMARY KEY )" );

      check_savepoint_names( connection_string );
      check_savepoint_lifetime( connection );
      check_savepoint_failures( connection_string );
      check_control_preconditions( *connection );
      check_transaction_options( *connection );
      check_invalid_options( *connection );
      check_control_failures( connection_string );
      check_control_response( connection_string );
      check_abandoned_stream( connection, { .rows_per_chunk = 1 } );
      check_abandoned_stream( connection, { .rows_per_chunk = 2 } );
      {
         const auto tr = connection->transaction();
         tr->send( "SELECT 10 / i FROM generate_series(1, 0, -1) i" );
         tr->set_chunk_mode( { .rows_per_chunk = 1 } );
         TEST_ASSERT( tr->get_result().as< int >() == 10 );
         tr->rollback();
         TEST_ASSERT( connection->is_idle() );
      }
      {
         const auto c = tao::pq::connection::create( tao::pq::internal::test_database() );
         {
            const auto tr = c->transaction();
            tr->send( "SELECT 1" );
            tr->set_chunk_mode( { .rows_per_chunk = 1 } );
            c->set_poll_callback( []( auto, auto ) -> tao::pq::poll::status { throw std::runtime_error( "poll failed" ); } );
         }
         TEST_ASSERT( !c->is_open() );
      }
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).empty() );

      {
         const auto parent = connection->transaction();
         const auto child = parent->subtransaction();
         check_rejected_copy( nullptr );
         check_rejected_copy( parent );
         tao::pq::table_writer writer( child, "COPY tao_transaction_test FROM STDIN" );
         check_rejected_copy( child );
         writer.insert( 42 );
         TEST_ASSERT( writer.finish() == 1 );
         tao::pq::table_reader reader( child, "COPY tao_transaction_test TO STDOUT" );
         check_rejected_copy( child );
         TEST_ASSERT( reader.get_row() );
         TEST_ASSERT( reader.row().as< int >() == 42 );
         TEST_ASSERT( !reader.get_row() );
         child->commit();
         check_rejected_copy( child );
         parent->rollback();
         check_rejected_copy( parent );
      }

      TEST_EXECUTE( connection->execute( "INSERT INTO tao_transaction_test VALUES ( 1 )" ) );  // auto-commit
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 1 );

      TEST_EXECUTE( connection->direct()->execute( "INSERT INTO tao_transaction_test VALUES ( 2 )" ) );  // auto-commit
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_EXECUTE( connection->transaction()->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );  // not committed
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_EXECUTE( connection->direct()->subtransaction()->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );  // not committed
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_EXECUTE( connection->transaction()->subtransaction()->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );  // not committed
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_THROWS( connection->transaction( { .access = tao::pq::access_mode::read_only } )->execute( "INSERT INTO tao_transaction_test VALUES ( 3 )" ) );
      TEST_ASSERT( connection->transaction( { .access = tao::pq::access_mode::read_only } )->execute( "SELECT * FROM tao_transaction_test" ).size() == 2 );

      TEST_THROWS_MESSAGE( "THROWS connection->transaction()", const auto tr = connection->transaction(); std::ignore = connection->transaction() );
      TEST_THROWS_MESSAGE( "THROWS connection->direct()", const auto tr = connection->transaction(); std::ignore = connection->direct() );
      TEST_THROWS_MESSAGE( "THROWS connection->transaction()", const auto tr = connection->direct(); std::ignore = connection->transaction() );
      TEST_THROWS_MESSAGE( "THROWS connection->direct()", const auto tr = connection->direct(); std::ignore = connection->direct() );

      TEST_THROWS_MESSAGE( "THROWS tr->subtransaction()", const auto tr = connection->transaction(); const auto st = tr->subtransaction(); std::ignore = tr->subtransaction() );
      TEST_THROWS_MESSAGE( "THROWS tr->subtransaction()", const auto tr = connection->direct(); const auto st = tr->subtransaction(); std::ignore = tr->subtransaction() );

      TEST_EXECUTE( std::ignore = connection->direct() );
      TEST_EXECUTE( connection->direct()->commit() );
      TEST_EXECUTE( connection->direct()->rollback() );

      TEST_EXECUTE( std::ignore = connection->direct()->subtransaction() );
      TEST_EXECUTE( connection->direct()->subtransaction()->commit() );
      TEST_EXECUTE( connection->direct()->subtransaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->direct()->subtransaction()->subtransaction() );
      TEST_EXECUTE( connection->direct()->subtransaction()->subtransaction()->commit() );
      TEST_EXECUTE( connection->direct()->subtransaction()->subtransaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->transaction() );
      TEST_EXECUTE( connection->transaction()->commit() );
      TEST_EXECUTE( connection->transaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->transaction()->subtransaction() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->commit() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->rollback() );

      TEST_EXECUTE( std::ignore = connection->transaction()->subtransaction()->subtransaction() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->subtransaction()->commit() );
      TEST_EXECUTE( connection->transaction()->subtransaction()->subtransaction()->rollback() );

      TEST_EXECUTE( check_nested( connection, connection->direct() ) );
      TEST_EXECUTE( check_nested( connection, connection->transaction() ) );

      TEST_EXECUTE( check_aborted_commit( connection->transaction() ) );
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test WHERE a = 3" ).empty() );
      TEST_EXECUTE( check_aborted_commit( connection->direct()->subtransaction() ) );
      TEST_ASSERT( connection->is_idle() );
      TEST_ASSERT( connection->execute( "SELECT * FROM tao_transaction_test WHERE a = 3" ).empty() );

      // An SQL error raised by COMMIT retains its SQLSTATE-specific exception.
      {
         connection->execute( "CREATE TEMP TABLE deferred_test ( a INTEGER CONSTRAINT deferred_key UNIQUE DEFERRABLE INITIALLY DEFERRED )" );
         const auto tr = connection->transaction();
         tr->execute( "INSERT INTO deferred_test VALUES ( 1 ), ( 1 )" );
         try {
            tr->commit();
            TEST_FAILED;
         }
         catch( const tao::pq::unique_violation& e ) {
            TEST_ASSERT( e.sqlstate == "23505" );
            TEST_ASSERT( e.diagnostics.table_name == "deferred_test" );
            TEST_ASSERT( e.diagnostics.constraint_name == "deferred_key" );
            TEST_ASSERT( e.diagnostics.detail );
         }
         TEST_ASSERT( connection->is_idle() );
         TEST_ASSERT( connection->execute( "SELECT * FROM deferred_test" ).empty() );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
