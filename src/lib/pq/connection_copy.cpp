// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection.hpp>

#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/result_status.hpp>

#include "internal/connection_receive.hpp"

namespace tao::pq
{
   using events = log::connection_t;

   auto connection::start_copy( const result_status expected, const internal::deadline end ) -> internal::native_result
   {
      internal::native_result result;
      try {
         result = read_native_result( end );
         if( !result ) {
            throw pq::error( "missing COPY response" );
         }
         const auto status = static_cast< result_status >( PQresultStatus( result.get() ) );
         if( status == expected ) {
            return result;
         }
         if( status == result_status::copy_in ) {
            result = finish_copy( copy_end::abort, end );
         }
         else if( status == result_status::copy_out ) {
            // Preserve the original COPY OUT status to report the direction mismatch.
            static_cast< void >( finish_copy( copy_end::cancel, end ) );
         }
         else {
            result = complete_response( std::move( result ), end );
         }
      }
      catch( ... ) {
         // Construction failed before a COPY destructor could take over cleanup.
         invalidate();
         throw;
      }

      switch( PQresultStatus( result.get() ) ) {
         case PGRES_COPY_OUT:
            throw pq::error( "COPY writer requires COPY FROM STDIN, got COPY TO STDOUT" );
         case PGRES_COMMAND_OK:
         case PGRES_TUPLES_OK:
            throw pq::error( ( expected == result_status::copy_in ) ? "COPY writer requires COPY FROM STDIN" : "COPY reader requires COPY TO STDOUT" );
         case PGRES_EMPTY_QUERY:
            throw pq::error( "unexpected empty query" );
         default:
            internal::throw_sqlstate( result.get() );
      }
   }

   auto connection::finish_copy( const copy_end action, const internal::deadline end ) -> internal::native_result
   {
      if( is_idle() ) {
         throw pq::error( "COPY already ended" );
      }
      try {
         // Destructors can reach this path without an explicit reader or writer operation.
         check_protocol_access();
         if( !m_pgconn ) {
            throw pq::connection_error( "connection closed during COPY" );
         }
         check_deadline( end );
         switch( action ) {
            case copy_end::cancel:
               cancel();
               [[fallthrough]];
            case copy_end::drain:
               clear_copy_data( end );
               break;
            case copy_end::read:
               break;
            case copy_end::commit:
               put_copy_end( end );
               break;
            case copy_end::abort:
               put_copy_end( end, "COPY FROM aborted" );
               break;
         }

         auto result = read_native_result( end );
         if( !result || ( ( PQresultStatus( result.get() ) != PGRES_COMMAND_OK ) && ( PQresultStatus( result.get() ) != PGRES_FATAL_ERROR ) ) ) {
            throw pq::error( "missing or unexpected COPY result" );
         }
         return complete_response( std::move( result ), end );
      }
      catch( ... ) {
         // Only a fully consumed response leaves the connection safe to reuse.
         invalidate();
         throw;
      }
   }

   auto connection::try_get_copy_data( copy_buffer& buffer, const internal::deadline* end ) -> std::optional< std::size_t >
   {
      const auto read_data = [ & ] {
#ifdef __cpp_lib_out_ptr
         return PQgetCopyData( m_pgconn.get(), std::out_ptr( buffer ), 1 );
#else
         char* ptr = nullptr;
         const auto size = PQgetCopyData( m_pgconn.get(), &ptr, 1 );
         buffer.reset( ptr );
         return size;
#endif
      };
      const auto result = internal::connection_log( *this ).call( &events::get_copy_data, *this, [ & ] {
         if( end ) {
            check_deadline( *end );
         }
         return receive( read_data );
      } );
      if( result > 0 ) {
         return static_cast< std::size_t >( result );
      }
      switch( result ) {
         case 0:
            return std::nullopt;

         case -1:
            return 0;

            // LCOV_EXCL_START
         case -2:
            throw pq::error( std::format( "PQgetCopyData() failed: {}", error_message_raw() ) );

         default:
            std::unreachable();
            // LCOV_EXCL_STOP
      }
   }

   auto connection::get_copy_data( copy_buffer& buffer, const internal::deadline end ) -> std::size_t
   {
      while( true ) {
         check_deadline( end );
         if( const auto size = try_get_copy_data( buffer, &end ) ) {
            return *size;
         }
         wait( false, end );
      }
   }

   void connection::clear_copy_data( const internal::deadline end )
   {
      copy_buffer buffer( nullptr, &PQfreemem );
      while( connection::get_copy_data( buffer, end ) > 0 ) {
         // The next read releases the previous buffer.
      }
   }

   auto connection::try_put_copy_data( const std::string_view data, const internal::deadline* end ) -> bool
   {
      static_assert( std::in_range< int >( copy_chunk_size ) );
      const auto write_data = [ & ] { return PQputCopyData( m_pgconn.get(), data.data(), static_cast< int >( data.size() ) ); };
      const auto result = internal::connection_log( *this ).call( &events::put_copy_data, *this, [ & ] {
         if( end ) {
            check_deadline( *end );
         }
         return receive( write_data ); }, data.size() );
      if( result < 0 ) {
         throw pq::error( std::format( "PQputCopyData() failed: {}", error_message_raw() ) );
      }
      return result == 1;
   }

   void connection::put_copy_data( std::string_view data, std::size_t& queued, const internal::deadline end )
   {
      check_deadline( end );
      while( !data.empty() ) {
         const auto chunk = data.substr( 0, copy_chunk_size );
         // libpq can keep accepting data while the socket is full. Count payload
         // across insertions and finish flushing before exceeding the limit.
         if( ( queued + chunk.size() ) > copy_chunk_size ) {
            while( !try_flush_impl() ) {
               wait( true, end );
               check_deadline( end );
            }
            queued = 0;
         }
         if( try_put_copy_data( chunk, &end ) ) {
            queued += chunk.size();
            data.remove_prefix( chunk.size() );
         }
         else {
            wait( true, end );
         }
         check_deadline( end );
      }
   }

   auto connection::try_put_copy_end( const char* error_message, const internal::deadline* end ) -> bool
   {
      const auto end_copy = [ & ] { return PQputCopyEnd( m_pgconn.get(), error_message ); };
      const auto result = internal::connection_log( *this ).call( &events::put_copy_end, *this, [ & ] {
         if( end ) {
            check_deadline( *end );
         }
         return receive( end_copy ); }, error_message != nullptr );
      if( result < 0 ) {
         throw pq::error( std::format( "PQputCopyEnd() failed: {}", connection::error_message_raw() ) );
      }
      return result == 1;
   }

   void connection::put_copy_end( const internal::deadline end, const char* error_message )
   {
      while( !try_put_copy_end( error_message, &end ) ) {
         wait( true, end );
      }
   }

}  // namespace tao::pq
