// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <exception>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>

#include <libpq-fe.h>

#include <tao/pq.hpp>

namespace
{
   using namespace tao::pq;

   void check_unique( const unique_violation& e )
   {
      TEST_ASSERT( e.sqlstate == "23505" );
      TEST_ASSERT( e.diagnostics.severity == "ERROR" );
      TEST_ASSERT( e.diagnostics.message_primary );
      TEST_ASSERT( e.diagnostics.detail );
      TEST_ASSERT( e.diagnostics.schema_name && e.diagnostics.schema_name->starts_with( "pg_temp_" ) );
      TEST_ASSERT( e.diagnostics.table_name == "diagnostic_items" );
      TEST_ASSERT( e.diagnostics.constraint_name == "diagnostic_items_key" );
   }

   void check_constraints( connection& conn )
   {
      conn.execute( "CREATE TEMP TABLE diagnostic_parent ( id INT PRIMARY KEY )" );
      conn.execute( "CREATE TEMP TABLE diagnostic_items ( id INT CONSTRAINT diagnostic_items_key UNIQUE, "
                    "name TEXT NOT NULL, parent INT CONSTRAINT diagnostic_parent_fk REFERENCES diagnostic_parent, "
                    "CONSTRAINT diagnostic_positive CHECK (id > 0) )" );
      conn.execute( "INSERT INTO diagnostic_items VALUES (1, 'first')" );

      try {
         conn.execute( "INSERT INTO diagnostic_items VALUES (1, 'duplicate')" );
         TEST_FAILED;
      }
      catch( const unique_violation& e ) {
         check_unique( e );
      }
      try {
         conn.execute( "INSERT INTO diagnostic_items VALUES (2, NULL)" );
         TEST_FAILED;
      }
      catch( const not_null_violation& e ) {
         TEST_ASSERT( e.sqlstate == "23502" );
         TEST_ASSERT( e.diagnostics.table_name == "diagnostic_items" );
         TEST_ASSERT( e.diagnostics.column_name == "name" );
      }
      try {
         conn.execute( "INSERT INTO diagnostic_items VALUES (2, 'second', 42)" );
         TEST_FAILED;
      }
      catch( const foreign_key_violation& e ) {
         TEST_ASSERT( e.sqlstate == "23503" );
         TEST_ASSERT( e.diagnostics.constraint_name == "diagnostic_parent_fk" );
         TEST_ASSERT( e.diagnostics.detail );
      }
      try {
         conn.execute( "INSERT INTO diagnostic_items VALUES (-1, 'negative')" );
         TEST_FAILED;
      }
      catch( const check_violation& e ) {
         TEST_ASSERT( e.sqlstate == "23514" );
         TEST_ASSERT( e.diagnostics.table_name == "diagnostic_items" );
         TEST_ASSERT( e.diagnostics.constraint_name == "diagnostic_positive" );
      }
   }

   void check_prepared( connection& conn )
   {
      try {
         std::ignore = conn.prepare( "bad_query", "SELECT )" );
         TEST_FAILED;
      }
      catch( const syntax_error& e ) {
         TEST_ASSERT( e.diagnostics.statement_position == 8 );
      }

      const auto insert = conn.prepare( "insert_item", "INSERT INTO diagnostic_items VALUES ($1, $2)" );
      try {
         conn.execute( insert, 1, "duplicate" );
         TEST_FAILED;
      }
      catch( const unique_violation& e ) {
         check_unique( e );
      }

      const auto pl = conn.pipeline();
      pl->send( insert, 1, "duplicate" );
      pl->send( "SELECT 1" );
      pl->sync();
      try {
         std::ignore = pl->get_result();
         TEST_FAILED;
      }
      catch( const unique_violation& e ) {
         check_unique( e );
      }
      TEST_ASSERT( pl->get_result().status() == result_status::pipeline_aborted );
      pl->consume_sync();
      pl->finish();
   }

   void check_streaming( connection& conn )
   {
      const auto tr = conn.direct();
      for( const bool single : { true, false } ) {
         tr->send( "SELECT 10 / i FROM generate_series(2, 0, -1) i" );
         if( single ) {
            tr->set_single_row_mode();
         }
         else {
            tr->set_chunk_mode( { .rows_per_chunk = 2 } );
         }
         TEST_ASSERT( tr->get_result().size() == ( single ? 1 : 2 ) );
         if( single ) {
            TEST_ASSERT( tr->get_result().size() == 1 );
         }
         try {
            std::ignore = tr->get_result();
            TEST_FAILED;
         }
         catch( const division_by_zero& e ) {
            TEST_ASSERT( e.sqlstate == "22012" );
            TEST_ASSERT( e.diagnostics.message_primary );
         }
      }
   }

   void check_copy( connection& conn )
   {
      try {
         table_reader reader( conn.direct(), "COPY (SELECT 1 + ) TO STDOUT" );
         TEST_FAILED;
      }
      catch( const syntax_error& e ) {
         TEST_ASSERT( e.diagnostics.statement_position );
      }

      table_writer writer( conn.direct(), "COPY diagnostic_items (id, name) FROM STDIN" );
      writer.insert( 1, "duplicate" );
      try {
         std::ignore = writer.commit();
         TEST_FAILED;
      }
      catch( const unique_violation& e ) {
         check_unique( e );
         TEST_ASSERT( std::string_view( e.location().file_name() ).ends_with( "copy_parser.cpp" ) );
         TEST_ASSERT( e.diagnostics.context );
      }
      TEST_ASSERT( conn.execute( "SELECT count(*) FROM diagnostic_items" ).as< int >() == 1 );
   }

   void check_deferred_errors( connection& conn )
   {
      conn.execute( "CREATE TEMP TABLE deferred_items ( id INT CONSTRAINT deferred_key UNIQUE DEFERRABLE INITIALLY DEFERRED )" );
      constexpr auto insert = "INSERT INTO deferred_items VALUES (1), (1)";
      constexpr auto returning = "INSERT INTO deferred_items VALUES (1), (1) RETURNING id";
      const auto expect_failure = []( const auto& operation ) {
         try {
            operation();
            TEST_FAILED;
         }
         catch( const unique_violation& e ) {
            TEST_ASSERT( e.sqlstate == "23505" );
            TEST_ASSERT( e.diagnostics.table_name == "deferred_items" );
            TEST_ASSERT( e.diagnostics.constraint_name == "deferred_key" );
            TEST_ASSERT( e.diagnostics.detail );
         }
      };
      const auto check_reuse = [ & ] {
         TEST_ASSERT( conn.is_idle() );
         TEST_ASSERT( conn.execute( "SELECT * FROM deferred_items" ).empty() );
      };

      expect_failure( [ & ] { conn.execute( insert ); } );
      check_reuse();
      const auto prepared_insert = conn.prepare( "deferred_insert", returning );
      expect_failure( [ & ] { conn.execute( prepared_insert ); } );
      check_reuse();
      for( const bool single : { true, false } ) {
         {
            const auto tr = conn.direct();
            tr->send( returning );
            if( single ) {
               tr->set_single_row_mode();
               TEST_ASSERT( tr->get_result().size() == 1 );
               TEST_ASSERT( tr->get_result().size() == 1 );
            }
            else {
               tr->set_chunk_mode( { .rows_per_chunk = 2 } );
               TEST_ASSERT( tr->get_result().size() == 2 );
            }
            expect_failure( [ & ] { std::ignore = tr->get_result(); } );
         }
         check_reuse();
      }

      table_writer writer( conn.direct(), "COPY deferred_items FROM STDIN" );
      writer.insert( 1 );
      writer.insert( 1 );
      expect_failure( [ & ] { std::ignore = writer.commit(); } );
      check_reuse();

      table_reader reader( conn.direct(), "COPY (INSERT INTO deferred_items VALUES (1), (1) RETURNING id) TO STDOUT" );
      TEST_ASSERT( reader.get_row() );
      TEST_ASSERT( reader.get_row() );
      expect_failure( [ & ] { std::ignore = reader.get_row(); } );
      check_reuse();

      for( const bool consume : { true, false } ) {
         const auto pl = conn.pipeline();
         pl->send( insert );
         pl->sync();
         pl->send( "SELECT count(*) FROM deferred_items" );
         pl->sync();
         TEST_ASSERT( pl->get_result().status() == result_status::command_ok );
         if( consume ) {
            expect_failure( [ & ] { pl->consume_sync(); } );
            pl->consume_sync();
         }
         else {
            expect_failure( [ & ] { std::ignore = pl->get_result(); } );
            TEST_ASSERT( pl->get_result().status() == result_status::pipeline_sync );
         }
         TEST_ASSERT( pl->get_result().as< int >() == 0 );
         pl->consume_sync();
         pl->finish();
         check_reuse();
      }

      conn.execute( "CREATE FUNCTION pg_temp.reject_insert() RETURNS trigger LANGUAGE plpgsql AS $$ "
                    "BEGIN RAISE EXCEPTION 'deferred failure' USING ERRCODE = '40001', DETAIL = 'at sync'; END $$" );
      conn.execute( "CREATE CONSTRAINT TRIGGER reject_insert AFTER INSERT ON deferred_items "
                    "DEFERRABLE INITIALLY DEFERRED FOR EACH ROW EXECUTE FUNCTION pg_temp.reject_insert()" );
      const auto pl = conn.pipeline();
      pl->send( "INSERT INTO deferred_items VALUES (2)" );
      pl->sync();
      TEST_ASSERT( pl->get_result().status() == result_status::command_ok );
      try {
         pl->consume_sync();
         TEST_FAILED;
      }
      catch( const serialization_failure& e ) {
         TEST_ASSERT( e.sqlstate == "40001" );
         TEST_ASSERT( e.diagnostics.detail == "at sync" );
      }
      TEST_ASSERT( pl->get_result().status() == result_status::pipeline_sync );
      pl->finish();
      check_reuse();
   }

   void check_failed_drain( const std::string& info )
   {
      const auto conn = connection::create( info );
      conn->execute( "CREATE TEMP TABLE deferred_items ( id INT UNIQUE DEFERRABLE INITIALLY DEFERRED )" );
      const auto logger = std::make_shared< tao::pq::log >();
      bool injected = false;
      logger->connection.get_result.result = [ & ]( const auto&, const PGresult* result ) {
         if( result && ( PQresultStatus( result ) == PGRES_FATAL_ERROR ) ) {
            // Replace the error's terminating null with an unexpected result.
            auto* raw = conn->underlying_raw_ptr();
            TEST_ASSERT( PQgetResult( raw ) == nullptr );
            TEST_ASSERT( PQsendQuery( raw, "SELECT 1" ) == 1 );
            injected = true;
         }
      };
      conn->set_log_handler( logger );
      TEST_THROWS( conn->execute( "INSERT INTO deferred_items VALUES (1), (1)" ) );
      TEST_ASSERT( injected );
      TEST_ASSERT( !conn->is_open() );
   }

   void check_lifetime( const std::string& info )
   {
      sql_diagnostics saved;
      std::optional< unique_violation > copy;
      std::exception_ptr original;
      {
         const auto pool = connection_pool::create( info, { .max_connections = 1 } );
         pool->execute( "CREATE TEMP TABLE diagnostic_items ( id INT CONSTRAINT diagnostic_items_key UNIQUE )" );
         pool->execute( "INSERT INTO diagnostic_items VALUES (1)" );
         try {
            pool->execute( "INSERT INTO diagnostic_items VALUES (1)" );
            TEST_FAILED;
         }
         catch( const unique_violation& e ) {
            saved = e.diagnostics;
            copy.emplace( e );
            original = std::current_exception();
         }

         // Query the same temporary table after the failing checkout returned.
         TEST_ASSERT( pool->statistics().idle == 1 );
         TEST_ASSERT( pool->execute( "SELECT id FROM diagnostic_items" ).as< int >() == 1 );
      }

      TEST_ASSERT( copy );
      check_unique( *copy );
      copy->diagnostics.constraint_name.reset();
      TEST_ASSERT( original );
      try {
         std::rethrow_exception( original );
      }
      catch( const unique_violation& e ) {
         check_unique( e );
         TEST_ASSERT( saved.detail == e.diagnostics.detail );
         TEST_ASSERT( std::string_view( e.what() ) == copy->what() );
      }
      original = nullptr;
      copy.reset();
      TEST_ASSERT( saved.constraint_name == "diagnostic_items_key" );
      TEST_ASSERT( saved.detail && !saved.detail->empty() );
   }

   void check_defaults( connection& conn )
   {
      TEST_ASSERT( conn.error_verbosity() == error_verbosity::default_verbosity );
      TEST_ASSERT( conn.error_context_visibility() == error_context_visibility::errors );
      // libpq's setters return the previous settings.
      TEST_ASSERT( PQsetErrorVerbosity( conn.underlying_raw_ptr(), PQERRORS_DEFAULT ) == PQERRORS_DEFAULT );
      TEST_ASSERT( PQsetErrorContextVisibility( conn.underlying_raw_ptr(), PQSHOW_CONTEXT_ERRORS ) == PQSHOW_CONTEXT_ERRORS );
   }

   void check_message_settings( connection& conn )
   {
      static_assert( noexcept( conn.error_verbosity() ) && noexcept( conn.reset_error_verbosity() ) );
      static_assert( noexcept( conn.error_context_visibility() ) && noexcept( conn.reset_error_context_visibility() ) );
      check_defaults( conn );
      TEST_ASSERT( std::format( "{}", error_verbosity::sqlstate ) == "sqlstate" );
      TEST_ASSERT( std::format( "{}", error_context_visibility::always ) == "always" );
      conn.execute( "SET client_min_messages = notice" );
      const auto error_message = [ & ] {
         try {
            conn.execute( "DO $$ BEGIN RAISE EXCEPTION 'primary_marker' USING DETAIL = 'detail_marker'; END $$" );
            TEST_FAILED;
         }
         catch( const raise_exception& e ) {
            TEST_ASSERT( e.sqlstate == "P0001" );
            TEST_ASSERT( e.diagnostics.message_primary == "primary_marker" );
            TEST_ASSERT( e.diagnostics.detail == "detail_marker" );
            return e;
         }
      };
      const auto notice_message = [ & ] {
         notice n;
         conn.set_notice_handler( [ & ]( const notice& value ) { n = value; } );
         conn.execute( "DO $$ BEGIN RAISE NOTICE 'notice_marker'; END $$" );
         conn.reset_notice_handler();
         TEST_ASSERT( n.diagnostics.message_primary == "notice_marker" );
         return n;
      };

      const auto original = error_message();
      TEST_ASSERT( original.diagnostics.context && std::string_view( original.what() ).contains( *original.diagnostics.context ) );
      const auto quiet = notice_message();
      TEST_ASSERT( quiet.diagnostics.context && !quiet.message.contains( *quiet.diagnostics.context ) );
      conn.set_error_context_visibility( error_context_visibility::always );
      const auto loud = notice_message();
      TEST_ASSERT( loud.diagnostics.context && loud.message.contains( *loud.diagnostics.context ) );
      conn.set_error_context_visibility( error_context_visibility::never );
      const auto hidden = error_message();
      TEST_ASSERT( hidden.diagnostics.context && !std::string_view( hidden.what() ).contains( *hidden.diagnostics.context ) );
      TEST_ASSERT( std::string_view( hidden.what() ).contains( "detail_marker" ) );
      conn.set_error_verbosity( error_verbosity::verbose );
      TEST_ASSERT( std::string_view( error_message().what() ).contains( "P0001" ) );
      conn.set_error_verbosity( error_verbosity::terse );
      TEST_ASSERT( !std::string_view( error_message().what() ).contains( "detail_marker" ) );
      conn.set_error_verbosity( error_verbosity::sqlstate );
      const auto brief = error_message();
      TEST_ASSERT( std::string_view( brief.what() ).contains( "P0001" ) );
      TEST_ASSERT( !std::string_view( brief.what() ).contains( "primary_marker" ) );
      try {
         conn.set_error_verbosity( static_cast< error_verbosity >( 255 ) );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
         TEST_ASSERT( conn.error_verbosity() == error_verbosity::sqlstate );
      }
      try {
         conn.set_error_context_visibility( static_cast< error_context_visibility >( 255 ) );
         TEST_FAILED;
      }
      catch( const std::invalid_argument& ) {
         TEST_ASSERT( conn.error_context_visibility() == error_context_visibility::never );
      }
      conn.reset_error_context_visibility();
      conn.reset_error_verbosity();
      check_defaults( conn );
      TEST_ASSERT( original.diagnostics.context && std::string_view( original.what() ).contains( *original.diagnostics.context ) );
      TEST_ASSERT( loud.diagnostics.context && loud.message.contains( *loud.diagnostics.context ) );
   }

   void check_pool_settings( const std::string& info )
   {
      const auto change = []( connection& c ) {
         c.set_error_verbosity( error_verbosity::sqlstate );
         c.set_error_context_visibility( error_context_visibility::always );
      };
      for( const bool prefill : { false, true } ) {
         const auto pool = connection_pool::create( info, { .initialize = change, .max_connections = 1 } );
         if( prefill ) {
            TEST_ASSERT( pool->add_connection() );
         }
         auto c = pool->connection();
         check_defaults( *c );
         const auto pid = c->backend_pid();
         change( *c );
         c.reset();
         c = pool->connection();
         TEST_ASSERT( c->backend_pid() == pid );
         check_defaults( *c );
      }
   }

   void run()
   {
      const auto info = internal::test_database();
      const auto conn = connection::create( info );
      check_message_settings( *conn );
      check_pool_settings( info );
      check_constraints( *conn );
      check_prepared( *conn );
      check_streaming( *conn );
      check_copy( *conn );
      check_deferred_errors( *conn );
      check_failed_drain( info );
      check_lifetime( info );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
