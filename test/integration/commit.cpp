// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <chrono>
#include <concepts>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <typeinfo>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   static_assert( std::derived_from< transaction_outcome_unknown, error > );
   static_assert( !std::derived_from< transaction_outcome_unknown, sql_error > );

   template< typename Cause >
   void check_unknown( const std::shared_ptr< transaction >& tr, const std::shared_ptr< tao::pq::log >& logger = std::make_shared< tao::pq::log >() )
   {
      const auto conn = tr->connection();
      std::vector< std::string > events;
      std::exception_ptr cause;
      logger->connection.invalidated = [ & ]( const auto& ) { events.emplace_back( "invalidated" ); };
      logger->transaction.commit_cleanup_failed = []( const auto& ) { TEST_FAILED; };
      logger->transaction.commit_outcome_unknown = [ & ]( const transaction& current ) {
         TEST_ASSERT( &current == tr.get() );
         TEST_ASSERT( !current.connection()->is_open() );
         cause = std::current_exception();
         events.emplace_back( "unknown" );
         throw std::runtime_error( "logging failed" );
      };
      conn->set_log_handler( logger );
      try {
         tr->commit();
         TEST_FAILED;
      }
      catch( const transaction_outcome_unknown& e ) {
         TEST_ASSERT( std::string_view( e.location().file_name() ).ends_with( "transaction.cpp" ) );
         try {
            std::rethrow_if_nested( e );
            TEST_FAILED;
         }
         catch( const Cause& nested ) {
            if constexpr( std::derived_from< Cause, sql_error > ) {
               TEST_ASSERT( std::string_view( nested.location().file_name() ).ends_with( "transaction.cpp" ) );
               TEST_ASSERT( nested.location().line() != e.location().line() );
               TEST_ASSERT( nested.diagnostics.message_primary == "commit failed" );
               TEST_ASSERT( nested.diagnostics.detail == nested.sqlstate );
            }
         }
      }
      TEST_ASSERT( !tr->connection() );
      TEST_ASSERT( !conn->is_open() );
      TEST_THROWS( tr->commit() );
      conn->reset_log_handler();
      TEST_ASSERT( events == std::vector< std::string >{ "invalidated", "unknown" } );
      TEST_ASSERT( cause );
      try {
         std::rethrow_exception( cause );
      }
      catch( const Cause& logged ) {
         if constexpr( std::derived_from< Cause, sql_error > ) {
            TEST_ASSERT( logged.diagnostics.detail == logged.sqlstate );
         }
      }
   }

   void check_lost_confirmation( const std::string& info )
   {
      using namespace std::chrono_literals;
      const auto observer = connection::create( info );
      observer->execute( "DROP TABLE IF EXISTS tao_commit_test" );
      observer->execute( "CREATE TABLE tao_commit_test ( id INTEGER PRIMARY KEY )" );
      const auto pool = connection_pool::create( info );
      {
         const auto conn = pool->connection();
         const auto tr = conn->transaction();
         tr->execute( "INSERT INTO tao_commit_test VALUES ( 42 )" );
         TEST_ASSERT( observer->execute( "SELECT id FROM tao_commit_test" ).empty() );

         // Withhold the response until another session has seen the committed row.
         struct poll_failure
         {};
         conn->set_poll_callback( [ & ]( auto, auto ) -> poll::status {
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            while( observer->execute( "SELECT id FROM tao_commit_test" ).empty() ) {
               TEST_ASSERT( std::chrono::steady_clock::now() < deadline );
               std::this_thread::sleep_for( 1ms );
            }
            throw poll_failure{};
         } );
         check_unknown< poll_failure >( tr );
      }
      TEST_ASSERT( pool->statistics().idle == 0 );
      TEST_ASSERT( observer->execute( "SELECT id FROM tao_commit_test" ).as< int >() == 42 );
      observer->execute( "DROP TABLE tao_commit_test" );
   }

   void check_timeout( const std::string& info )
   {
      const auto conn = connection::create( info );
      const auto tr = conn->direct()->subtransaction();
      conn->set_poll_callback( []( auto, auto ) { return poll::status::timeout; } );
      check_unknown< timeout_reached >( tr );
   }

   void check_closed_before_commit( const std::string& info )
   {
      const auto conn = connection::create( info );
      const auto tr = conn->transaction();
      conn->set_poll_callback( []( auto, auto ) { return poll::status::timeout; } );
      try {
         tr->execute( "SELECT 1" );
         TEST_FAILED;
      }
      catch( const timeout_reached& ) {
      }
      TEST_ASSERT( !conn->is_open() );
      try {
         (void)conn->quote_identifier( "name" );
         TEST_FAILED;
      }
      catch( const connection_error& ) {
      }
      try {
         tr->commit();
         TEST_FAILED;
      }
      catch( const connection_error& ) {
      }
   }

   void check_invalid_response( const std::string& info, const bool replace )
   {
      const auto conn = connection::create( info );
      const auto tr = conn->transaction();
      const auto logger = std::make_shared< tao::pq::log >();
      logger->connection.send_query.result = [ & ]( const auto&, int sent ) {
         // Consume the confirmation before taoPQ can see it, optionally substituting another tag.
         TEST_ASSERT( sent == 1 );
         auto* raw = conn->underlying_raw_ptr();
         const std::unique_ptr< PGresult, decltype( &PQclear ) > result( PQgetResult( raw ), &PQclear );
         TEST_ASSERT( result && ( PQresultStatus( result.get() ) == PGRES_COMMAND_OK ) );
         if( replace ) {
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "RESET statement_timeout" ) == 1 );
         }
      };
      check_unknown< error >( tr, logger );
   }

   void check_server_error( const std::string& info, const std::string& state )
   {
      const auto conn = connection::create( info );
      conn->execute( "CREATE TEMP TABLE deferred_test ( code TEXT )" );
      conn->execute( "CREATE FUNCTION pg_temp.fail_commit() RETURNS trigger LANGUAGE plpgsql AS $$ "
                     "BEGIN RAISE EXCEPTION 'commit failed' USING ERRCODE = NEW.code, DETAIL = NEW.code; END $$" );
      conn->execute( "CREATE CONSTRAINT TRIGGER fail_commit AFTER INSERT ON deferred_test "
                     "DEFERRABLE INITIALLY DEFERRED FOR EACH ROW EXECUTE FUNCTION pg_temp.fail_commit()" );
      const auto tr = conn->transaction();
      tr->execute( "INSERT INTO deferred_test VALUES ( $1 )", state );
      if( state == "08007" ) {
         check_unknown< transaction_resolution_unknown >( tr );
      }
      else if( state == "40003" ) {
         check_unknown< statement_completion_unknown >( tr );
      }
      else {
         try {
            tr->commit();
            TEST_FAILED;
         }
         catch( const sql_error& e ) {
            TEST_ASSERT( typeid( e ) == ( ( state == "40001" ) ? typeid( serialization_failure ) : typeid( sql_error ) ) );
            TEST_ASSERT( e.sqlstate == state );
            TEST_ASSERT( e.diagnostics.detail == state );
         }
         TEST_ASSERT( conn->is_idle() );
      }
   }

   enum class cleanup_fault
   {
      extra_result,
      not_idle
   };

   void check_cleanup_failure( const std::string& info, const bool aborted, const cleanup_fault fault, const bool with_parent )
   {
      const auto conn = connection::create( info );
      const auto tr = with_parent ? conn->direct()->subtransaction() : conn->transaction();
      if( aborted ) {
         TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
      }
      const auto logger = std::make_shared< tao::pq::log >();
      std::vector< std::string > events;
      std::exception_ptr failure;
      logger->connection.invalidated = [ & ]( const auto& ) { events.emplace_back( "invalidated" ); };
      logger->transaction.commit_outcome_unknown = []( const auto& ) { TEST_FAILED; };
      logger->transaction.commit_cleanup_failed = [ & ]( const transaction& current ) {
         TEST_ASSERT( &current == tr.get() );
         TEST_ASSERT( !current.connection()->is_open() );
         failure = std::current_exception();
         events.emplace_back( "cleanup failed" );
         throw std::runtime_error( "logging failed" );
      };
      logger->transaction.commit_rolled_back = [ & ]( const auto& ) { events.emplace_back( "rolled back" ); };
      bool injected = false;
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* result ) {
         if( !injected && result && ( PQresultStatus( result ) == PGRES_COMMAND_OK ) ) {
            // After confirmation, leave either an unread result or an open transaction.
            auto* raw = conn->underlying_raw_ptr();
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            if( fault == cleanup_fault::extra_result ) {
               TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
            }
            else {
               PQclear( PQexec( raw, "BEGIN" ) );
               TEST_ASSERT( PQtransactionStatus( raw ) == PQTRANS_INTRANS );
            }
            injected = true;
         }
      };
      conn->set_log_handler( logger );
      try {
         tr->commit();
         TEST_ASSERT( !aborted );
      }
      catch( const commit_rolled_back& ) {
         TEST_ASSERT( aborted );
      }
      TEST_ASSERT( injected );
      if( aborted ) {
         TEST_ASSERT( events == std::vector< std::string >{ "invalidated", "cleanup failed", "rolled back" } );
      }
      else {
         TEST_ASSERT( events == std::vector< std::string >{ "invalidated", "cleanup failed" } );
      }
      TEST_ASSERT( failure );
      try {
         std::rethrow_exception( failure );
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string( e.what() ).contains( ( fault == cleanup_fault::extra_result ) ? "unexpected result status" : "connection not idle" ) );
      }
      TEST_ASSERT( !conn->is_open() );
      TEST_ASSERT( !tr->connection() );
   }

   void run()
   {
      const auto info = internal::test_database();
      check_lost_confirmation( info );
      check_timeout( info );
      check_closed_before_commit( info );
      check_invalid_response( info, false );
      check_invalid_response( info, true );
      check_server_error( info, "08007" );
      check_server_error( info, "40003" );
      check_server_error( info, "40001" );
      check_server_error( info, "ZZ999" );
      for( const bool with_parent : { false, true } ) {
         check_cleanup_failure( info, false, cleanup_fault::extra_result, with_parent );
         check_cleanup_failure( info, true, cleanup_fault::extra_result, with_parent );
         check_cleanup_failure( info, false, cleanup_fault::not_idle, with_parent );
      }
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
