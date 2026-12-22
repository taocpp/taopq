// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <exception>
#include <memory>
#include <optional>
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
      TEST_ASSERT( e.diagnostics.severity() == "ERROR" );
      TEST_ASSERT( e.diagnostics.message_primary() );
      TEST_ASSERT( e.diagnostics.detail() );
      const auto schema = e.diagnostics.schema_name();
      TEST_ASSERT( schema && schema->starts_with( "pg_temp_" ) );
      TEST_ASSERT( e.diagnostics.table_name() == "diagnostic_items" );
      TEST_ASSERT( e.diagnostics.constraint_name() == "diagnostic_items_key" );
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
         TEST_ASSERT( e.diagnostics.table_name() == "diagnostic_items" );
         TEST_ASSERT( e.diagnostics.column_name() == "name" );
      }
      try {
         conn.execute( "INSERT INTO diagnostic_items VALUES (2, 'second', 42)" );
         TEST_FAILED;
      }
      catch( const foreign_key_violation& e ) {
         TEST_ASSERT( e.sqlstate == "23503" );
         TEST_ASSERT( e.diagnostics.constraint_name() == "diagnostic_parent_fk" );
         TEST_ASSERT( e.diagnostics.detail() );
      }
      try {
         conn.execute( "INSERT INTO diagnostic_items VALUES (-1, 'negative')" );
         TEST_FAILED;
      }
      catch( const check_violation& e ) {
         TEST_ASSERT( e.sqlstate == "23514" );
         TEST_ASSERT( e.diagnostics.table_name() == "diagnostic_items" );
         TEST_ASSERT( e.diagnostics.constraint_name() == "diagnostic_positive" );
      }
   }

   void check_prepared( connection& conn )
   {
      try {
         std::ignore = conn.prepare( "bad_query", "SELECT )" );
         TEST_FAILED;
      }
      catch( const syntax_error& e ) {
         TEST_ASSERT( e.diagnostics.statement_position() == 8 );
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
            tr->set_chunk_mode( 2 );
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
            TEST_ASSERT( e.diagnostics.message_primary() );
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
         TEST_ASSERT( e.diagnostics.statement_position() );
      }

      table_writer writer( conn.direct(), "COPY diagnostic_items (id, name) FROM STDIN" );
      writer.insert( 1, "duplicate" );
      try {
         std::ignore = writer.commit();
         TEST_FAILED;
      }
      catch( const unique_violation& e ) {
         check_unique( e );
         TEST_ASSERT( e.diagnostics.context() );
      }
      TEST_ASSERT( conn.execute( "SELECT count(*) FROM diagnostic_items" ).as< int >() == 1 );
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
         TEST_ASSERT( pool->size() == 1 );
         TEST_ASSERT( pool->execute( "SELECT id FROM diagnostic_items" ).as< int >() == 1 );
      }

      TEST_ASSERT( copy );
      check_unique( *copy );
      copy->diagnostics = {};
      TEST_ASSERT( !copy->diagnostics.constraint_name() );
      TEST_ASSERT( original );
      try {
         std::rethrow_exception( original );
      }
      catch( const unique_violation& e ) {
         check_unique( e );
         TEST_ASSERT( saved.detail() == e.diagnostics.detail() );
         TEST_ASSERT( std::string_view( e.what() ) == copy->what() );
      }
      original = nullptr;
      copy.reset();
      TEST_ASSERT( saved.constraint_name() == "diagnostic_items_key" );
      const auto detail = saved.detail();
      TEST_ASSERT( detail && !detail->empty() );
   }

   void check_result_owner( const std::string& info )
   {
      sql_diagnostics saved;
      std::weak_ptr< const PGresult > owner;
      {
         const auto conn = connection::create( info );
         const std::shared_ptr< PGresult > result( PQexec( conn->underlying_raw_ptr(), "SELECT )" ), &PQclear );
         TEST_ASSERT( result );
         owner = result;
         try {
            internal::throw_sqlstate( result );
         }
         catch( const syntax_error& e ) {
            saved = e.diagnostics;
         }
      }
      // First lookup after the exception, connection and original owner are gone.
      TEST_ASSERT( !owner.expired() );
      TEST_ASSERT( saved.statement_position() == 8 );
      const auto message = saved.message_primary();
      TEST_ASSERT( message == saved.message_primary() );
      saved = {};
      TEST_ASSERT( owner.expired() );
      TEST_ASSERT( message && !message->empty() );
   }

   void run()
   {
      const auto info = internal::getenv( "TAOPQ_TEST_DATABASE", "dbname=template1" );
      const auto conn = connection::create( info );
      check_constraints( *conn );
      check_prepared( *conn );
      check_streaming( *conn );
      check_copy( *conn );
      check_lifetime( info );
      check_result_owner( info );
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
