// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

// Standalone comparison. See doc/Diagnostics-Experiment.md.
#include <tao/pq/exception.hpp>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <utility>

#include <libpq-fe.h>

namespace
{
   // Single-threaded probe. Track ordinary C++ allocations separately from libpq.
   struct sample
   {
      std::size_t calls = 0;
      std::size_t bytes = 0;
   };

   sample* tracking = nullptr;
   bool cleared = false;

   void clear_result( PGresult* result )
   {
      cleared = true;
      PQclear( result );
   }

   struct allocation
   {
      void* pointer;
      std::size_t size;
   };

   allocation live[ 64 ]{};

   void record( void* p, const std::size_t size )
   {
      for( auto& item : live ) {
         if( !item.pointer ) {
            item = { p, size };
            return;
         }
      }
      std::abort();
   }

   auto retained() -> std::size_t
   {
      std::size_t total = 0;
      for( const auto& item : live ) {
         total += item.size;
      }
      return total;
   }
}  // namespace

void* operator new( std::size_t size )
{
   if( auto* p = std::malloc( size ? size : 1 ) ) {
      if( tracking ) {
         record( p, size );
         ++tracking->calls;
         tracking->bytes += size;
      }
      return p;
   }
   throw std::bad_alloc();
}

void operator delete( void* p ) noexcept
{
   for( auto& item : live ) {
      if( item.pointer == p ) {
         item = {};
         break;
      }
   }
   std::free( p );
}

void operator delete( void* p, std::size_t ) noexcept
{
   ::operator delete( p );
}

namespace
{
   using namespace tao::pq;

   void measure( PGconn* conn, const char* query, const bool shared )
   {
      cleared = false;
      std::unique_ptr< PGresult, decltype( &clear_result ) > result( PQexec( conn, query ), &clear_result );
      if( !result || !PQresultErrorField( result.get(), PG_DIAG_SQLSTATE ) ) {
         throw error( PQerrorMessage( conn ) );
      }
      const auto bytes = PQresultMemorySize( result.get() );
      sample owner, dispatch, read, repeat, copy;
      std::shared_ptr< const PGresult > common;
      if( shared ) {
         tracking = &owner;
         common = std::move( result );
         tracking = nullptr;
      }
      try {
         tracking = &dispatch;
#ifdef TAOPQ_EAGER
         internal::throw_sqlstate( shared ? common.get() : result.get() );
#else
         if( shared ) {
            internal::throw_sqlstate( common );
         }
         internal::throw_sqlstate( std::move( result ) );
#endif
      }
      catch( const sql_error& e ) {
         tracking = nullptr;
         common.reset();
         result.reset();
         const auto held = sizeof( sql_error ) + retained() + ( cleared ? 0 : bytes );
         for( auto* counter : { &read, &repeat } ) {
            tracking = counter;
#ifdef TAOPQ_EAGER
            const auto& message = e.diagnostics.message_primary;
#else
            const auto message = e.diagnostics.message_primary();
#endif
            tracking = nullptr;
            if( !message || message->empty() ) {
               std::abort();
            }
         }
         tracking = &copy;
         const sql_error saved( e );
         tracking = nullptr;
         std::printf( "%s %-6s result=%zu held=%zu owner=%zu/%zu throw=%zu/%zu read=%zu/%zu repeat=%zu/%zu copy=%zu/%zu\n",
                      saved.sqlstate.c_str(),
                      shared ? "shared" : "unique",
                      bytes,
                      held,
                      owner.calls,
                      owner.bytes,
                      dispatch.calls,
                      dispatch.bytes,
                      read.calls,
                      read.bytes,
                      repeat.calls,
                      repeat.bytes,
                      copy.calls,
                      copy.bytes );
      }
   }
}  // namespace

auto main() -> int
{
   const auto* info = std::getenv( "TAOPQ_TEST_DATABASE" );
   if( !info || !*info ) {
      return 1;
   }
   const std::unique_ptr< PGconn, decltype( &PQfinish ) > conn( PQconnectdb( info ), &PQfinish );
   if( !conn || PQstatus( conn.get() ) != CONNECTION_OK ) {
      return 1;
   }
   std::printf( "libpq=%d server=%d diagnostics=%zu sql_error=%zu unique_violation=%zu\n",
                PQlibVersion(),
                PQserverVersion( conn.get() ),
                sizeof( sql_diagnostics ),
                sizeof( sql_error ),
                sizeof( unique_violation ) );
   for( const auto* query : { "SELECT )",
                              "DO $$ BEGIN RAISE unique_violation USING MESSAGE = 'duplicate key in the user table', "
                              "CONSTRAINT = 'users_email_key', DETAIL = 'The email address already exists.'; END $$",
                              "DO $$ BEGIN RAISE EXCEPTION USING MESSAGE = 'large', DETAIL = repeat('x', 8192); END $$" } ) {
      for( const bool shared : { true, false } ) {
         measure( conn.get(), query, shared );
         if( !cleared || retained() != 0 ) {
            std::abort();
         }
      }
   }
}
