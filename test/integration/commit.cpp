// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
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
#include <thread>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   static_assert( std::derived_from< transaction_outcome_unknown, error > );
   static_assert( !std::derived_from< transaction_outcome_unknown, sql_error > );

   template< typename Cause >
   void check_unknown( const std::shared_ptr< transaction >& tr )
   {
      const auto conn = tr->connection();
      try {
         tr->commit();
         TEST_FAILED;
      }
      catch( const transaction_outcome_unknown& e ) {
         try {
            std::rethrow_if_nested( e );
            TEST_FAILED;
         }
         catch( const Cause& ) {
         }
      }
      TEST_ASSERT( !tr->connection() );
      TEST_ASSERT( !conn->is_open() );
      TEST_THROWS( tr->commit() );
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
         conn->set_poll_callback( [ & ]( int, bool, int ) -> poll::status {
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            while( observer->execute( "SELECT id FROM tao_commit_test" ).empty() ) {
               TEST_ASSERT( std::chrono::steady_clock::now() < deadline );
               std::this_thread::sleep_for( 1ms );
            }
            throw poll_failure{};
         } );
         check_unknown< poll_failure >( tr );
      }
      TEST_ASSERT( pool->size() == 0 );
      TEST_ASSERT( observer->execute( "SELECT id FROM tao_commit_test" ).as< int >() == 42 );
      observer->execute( "DROP TABLE tao_commit_test" );
   }

   void check_timeout( const std::string& info )
   {
      const auto conn = connection::create( info );
      const auto tr = conn->direct()->subtransaction();
      conn->set_poll_callback( []( int, bool, int ) { return poll::status::timeout; } );
      check_unknown< timeout_reached >( tr );
   }

   void check_closed_before_commit( const std::string& info )
   {
      const auto conn = connection::create( info );
      const auto tr = conn->transaction();
      conn->set_poll_callback( []( int, bool, int ) { return poll::status::timeout; } );
      try {
         tr->execute( "SELECT 1" );
         TEST_FAILED;
      }
      catch( const timeout_reached& ) {
      }
      TEST_ASSERT( !conn->is_open() );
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
         TEST_ASSERT( result && PQresultStatus( result.get() ) == PGRES_COMMAND_OK );
         if( replace ) {
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "RESET statement_timeout" ) == 1 );
         }
      };
      conn->set_log_handler( logger );
      check_unknown< error >( tr );
   }

   void check_server_error( const std::string& info, const std::string& state )
   {
      const auto conn = connection::create( info );
      conn->execute( "CREATE TEMP TABLE deferred_test ( code TEXT )" );
      conn->execute( "CREATE FUNCTION pg_temp.fail_commit() RETURNS trigger LANGUAGE plpgsql AS $$ "
                     "BEGIN RAISE EXCEPTION 'commit failed' USING ERRCODE = NEW.code; END $$" );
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
         catch( const serialization_failure& e ) {
            TEST_ASSERT( e.sqlstate == state );
         }
         TEST_ASSERT( conn->is_idle() );
      }
   }

   void check_cleanup_failure( const std::string& info, const bool aborted )
   {
      const auto conn = connection::create( info );
      const auto tr = conn->transaction();
      if( aborted ) {
         TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
      }
      // Replace the final null separator with an extra result after the command tag.
      const auto logger = std::make_shared< tao::pq::log >();
      bool injected = false;
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* result ) {
         if( !injected && result && PQresultStatus( result ) == PGRES_COMMAND_OK ) {
            auto* raw = conn->underlying_raw_ptr();
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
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
      TEST_ASSERT( !conn->is_open() );
      TEST_ASSERT( !tr->connection() );
   }

   void run()
   {
      const auto info = internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      check_lost_confirmation( info );
      check_timeout( info );
      check_closed_before_commit( info );
      check_invalid_response( info, false );
      check_invalid_response( info, true );
      check_server_error( info, "08007" );
      check_server_error( info, "40003" );
      check_server_error( info, "40001" );
      check_cleanup_failure( info, false );
      check_cleanup_failure( info, true );
   }
}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
