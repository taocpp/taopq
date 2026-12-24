// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/large_object.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <ios>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <libpq-fe.h>
#include <libpq/libpq-fs.h>

#include <tao/pq/binary.hpp>
#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/pipeline_status.hpp>
#include <tao/pq/transaction.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   namespace
   {
      [[nodiscard]] constexpr auto to_mode( const std::ios_base::openmode m ) -> int
      {
         constexpr auto access = std::ios_base::in | std::ios_base::out;
         if( ( m & access ) == 0 || ( m & ( access | std::ios_base::binary ) ) != m ) {
            throw std::invalid_argument( "invalid large object open mode" );
         }
         return ( ( ( m & std::ios_base::in ) != 0 ) ? INV_READ : 0 ) | ( ( ( m & std::ios_base::out ) != 0 ) ? INV_WRITE : 0 );
      }

      [[nodiscard]] constexpr auto to_whence( const std::ios_base::seekdir whence ) -> int
      {
         switch( whence ) {
            case std::ios_base::beg:
               return SEEK_SET;
            case std::ios_base::cur:
               return SEEK_CUR;
            case std::ios_base::end:
               return SEEK_END;
            default:
               throw std::invalid_argument( "invalid large object seek direction" );
         }
      }

      // Check before allocating a read buffer or passing a request to libpq.
      void check_transfer_size( const std::size_t size )
      {
         if( !std::in_range< int >( size ) ) {
            throw std::length_error( "large object transfer size exceeds integer range" );
         }
      }

      using events = log::large_object_t;

      template< auto Event, typename F, typename... Args >
      auto logged_call( connection& c, F call, Args... args ) noexcept
      {
         const internal::log_dispatch logger( c.log_handler(), &log::large_object );
         return logger.call( Event, c, [ & ] { return call( c.underlying_raw_ptr(), args... ); }, args... );
      }

      // Validate before entering the non-throwing resize_and_overwrite callback.
      [[nodiscard]] auto read_noexcept( connection& conn, const int fd, char* data, const std::size_t size ) noexcept -> int
      {
         return logged_call< &events::read >( conn, [ data ]( PGconn* c, int descriptor, std::size_t bytes ) { return lo_read( c, descriptor, data, bytes ); }, fd, size );
      }

   }  // namespace

   void large_object::check_read_result( const connection& conn, const int result )
   {
      if( result == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::read() failed: {}", conn.error_message_raw() ) );
      }
   }

   auto large_object::checked_connection() const -> connection&
   {
      if( !m_transaction ) {
         throw std::logic_error( "large object is closed" );
      }
      return checked_connection( m_transaction );
   }

   auto large_object::checked_connection( const std::shared_ptr< transaction >& tr ) -> connection&
   {
      if( !tr ) {
         throw std::invalid_argument( "missing transaction" );
      }
      tr->check_current_transaction();
      if( tr->m_kind == transaction::kind::direct ) {
         throw std::logic_error( "large objects require a database transaction" );
      }
      auto& conn = *tr->m_connection;
      const auto status = conn.effective_transaction_status();
      if( status == transaction_status::unknown ) {
         throw pq::connection_error( "large object connection is unavailable" );
      }
      if( status == transaction_status::error ) {
         throw std::logic_error( "large object operation in an aborted transaction" );
      }
      if( status != transaction_status::in_transaction || conn.pipeline_status() != pipeline_status::off ) {
         throw std::logic_error( "large objects require a current database transaction without pending commands" );
      }
      return conn;
   }

   auto large_object::create( const std::shared_ptr< transaction >& transaction, const oid desired_id ) -> oid
   {
      auto& conn = checked_connection( transaction );
      const auto keep_alive = transaction->shared_from_this();
      const oid id = logged_call< &events::create >( conn, []( PGconn* c, oid requested ) { return static_cast< oid >( lo_create( c, std::to_underlying( requested ) ) ); }, desired_id );
      if( id == oid::invalid ) {
         throw pq::error( std::format( "tao::pq::large_object::create() failed: {}", conn.error_message_raw() ) );
      }
      return id;
   }

   void large_object::remove( const std::shared_ptr< transaction >& transaction, const oid id )
   {
      auto& conn = checked_connection( transaction );
      const auto keep_alive = transaction->shared_from_this();
      const auto result = logged_call< &events::remove >( conn, []( PGconn* c, oid target ) { return lo_unlink( c, std::to_underlying( target ) ); }, id );
      if( result == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::remove() failed: {}", conn.error_message_raw() ) );
      }
   }

   auto large_object::import_file_impl( const std::shared_ptr< transaction >& transaction, const char* filename, const oid desired_id ) -> oid
   {
      auto& conn = checked_connection( transaction );
      const auto keep_alive = transaction->shared_from_this();
      const oid id = logged_call< &events::import_file >( conn, [ filename ]( PGconn* c, oid requested ) { return static_cast< oid >( lo_import_with_oid( c, filename, std::to_underlying( requested ) ) ); }, desired_id );
      if( id == oid::invalid ) {
         throw pq::error( std::format( "tao::pq::large_object::import_file() failed: {}", conn.error_message_raw() ) );
      }
      return id;
   }

   void large_object::export_file_impl( const std::shared_ptr< transaction >& transaction, const oid id, const char* filename )
   {
      auto& conn = checked_connection( transaction );
      const auto keep_alive = transaction->shared_from_this();
      const auto result = logged_call< &events::export_file >( conn, [ filename ]( PGconn* c, oid target ) { return lo_export( c, std::to_underlying( target ), filename ); }, id );
      if( result == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::export_file() failed: {}", conn.error_message_raw() ) );
      }
   }

   large_object::large_object( const std::shared_ptr< transaction >& transaction, const oid id, const std::ios_base::openmode m )
      : m_transaction( transaction )
   {
      auto& conn = checked_connection( m_transaction );
      const auto mode = to_mode( m );
      m_fd = logged_call< &events::open >( conn, [ mode ]( PGconn* c, oid target, std::ios_base::openmode ) { return lo_open( c, std::to_underlying( target ), mode ); }, id, m );
      if( m_fd == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::open() failed: {}", conn.error_message_raw() ) );
      }
   }

   large_object::~large_object()
   {
      try {
         close();
      }
      catch( ... ) {
         if( m_transaction && m_transaction->m_connection ) {
            const auto& c = *m_transaction->m_connection;
            internal::log_dispatch( c.log_handler(), &log::large_object ).cleanup( c, &log::large_object_t::destructor_close_failed, *this );
         }
      }
   }

   auto large_object::operator=( large_object&& rhs ) noexcept( false ) -> large_object&
   {
      if( this != &rhs ) {
         close();
         m_transaction = std::move( rhs.m_transaction );
         m_fd = rhs.m_fd;
      }
      return *this;
   }

   auto large_object::is_open() const noexcept -> bool
   {
      if( !m_transaction ) {
         return false;
      }
      const auto& c = m_transaction->m_connection;
      return c && c->is_open() && !c->is_idle();
   }

   void large_object::close()
   {
      // A descriptor must never be closed in a later transaction on the same connection.
      if( is_open() ) {
         auto& conn = checked_connection();
         const auto result = logged_call< &events::close >( conn, lo_close, m_fd );
         if( result == -1 ) {
            throw pq::error( std::format( "tao::pq::large_object::close() failed: {}", conn.error_message_raw() ) );
         }
      }
      m_transaction.reset();
   }

   auto large_object::read( char* data, const std::size_t size ) -> std::size_t
   {
      auto& conn = checked_connection();
      check_transfer_size( size );
      if( size == 0 ) {
         return 0;
      }
      if( !data ) {
         throw std::invalid_argument( "null large object buffer" );
      }
      const auto result = read_noexcept( conn, m_fd, data, size );
      check_read_result( conn, result );
      return result;
   }

   void large_object::write( const char* data, const std::size_t size )
   {
      auto& conn = checked_connection();
      check_transfer_size( size );
      if( size == 0 ) {
         return;
      }
      if( !data ) {
         throw std::invalid_argument( "null large object buffer" );
      }
      const auto result = logged_call< &events::write >( conn, [ data ]( PGconn* c, int fd, std::size_t bytes ) { return lo_write( c, fd, data, bytes ); }, m_fd, size );
      if( result == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::write() failed: {}", conn.error_message_raw() ) );
      }
      if( !std::cmp_equal( result, size ) ) {
         throw pq::error( std::format( "tao::pq::large_object::write() wrote {} of {} bytes", result, size ) );
      }
   }

   void large_object::resize( const std::int64_t size )
   {
      auto& conn = checked_connection();
      if( size < 0 ) {
         throw std::invalid_argument( "negative large object size" );
      }
      const auto result = logged_call< &events::resize >( conn, lo_truncate64, m_fd, size );
      if( result == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::resize() failed: {}", conn.error_message_raw() ) );
      }
   }

   auto large_object::seek( const std::int64_t offset, const std::ios_base::seekdir whence ) -> std::int64_t
   {
      auto& conn = checked_connection();
      const auto origin = to_whence( whence );
      if( whence == std::ios_base::beg && offset < 0 ) {
         throw std::invalid_argument( "negative absolute large object position" );
      }
      const auto result = logged_call< &events::seek >( conn, [ origin ]( PGconn* c, int fd, std::int64_t pos, std::ios_base::seekdir ) { return lo_lseek64( c, fd, pos, origin ); }, m_fd, offset, whence );
      if( result == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::seek() failed: {}", conn.error_message_raw() ) );
      }
      return result;
   }

   auto large_object::tell() const -> std::int64_t
   {
      auto& conn = checked_connection();
      const auto pos = logged_call< &events::tell >( conn, lo_tell64, m_fd );
      if( pos == -1 ) {
         throw pq::error( std::format( "tao::pq::large_object::tell() failed: {}", conn.error_message_raw() ) );
      }
      return pos;
   }

   template<>
   auto large_object::read< std::string >( const std::size_t size ) -> std::string
   {
      auto& conn = checked_connection();
      check_transfer_size( size );
      if( size == 0 ) {
         return {};
      }
      std::string nrv;
      int result = 0;
      nrv.resize_and_overwrite( size, [ & ]( char* buf, std::size_t buf_size ) noexcept {
         result = read_noexcept( conn, m_fd, buf, buf_size );
         return std::max( result, 0 );
      } );
      check_read_result( conn, result );
      return nrv;
   }

   template<>
   auto large_object::read< binary >( const std::size_t size ) -> binary
   {
      auto& conn = checked_connection();
      check_transfer_size( size );
      if( size == 0 ) {
         return {};
      }
      binary nrv( size );
      const auto result = read_noexcept( conn, m_fd, reinterpret_cast< char* >( nrv.data() ), size );
      check_read_result( conn, result );
      nrv.resize( result );
      return nrv;
   }

}  // namespace tao::pq
