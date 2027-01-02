// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/compare.hpp"
#include "utils/getenv.hpp"
#include "utils/macros.hpp"
#include "utils/run.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <ios>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#include <tao/pq.hpp>

namespace
{
   static_assert( std::is_nothrow_move_constructible_v< tao::pq::large_object > );
   static_assert( !std::is_copy_constructible_v< tao::pq::large_object > );
   static_assert( std::is_nothrow_destructible_v< tao::pq::large_object > );
   static_assert( noexcept( std::declval< const tao::pq::large_object& >().is_open() ) );

   template< typename T >
   concept read_buffer = requires( tao::pq::large_object& object, T&& data ) {
      { object.read( std::forward< T >( data ) ) } -> std::same_as< std::size_t >;
   };

   template< typename T >
   concept read_pointer = requires( tao::pq::large_object& object, T* data ) {
      { object.read( data, 1 ) } -> std::same_as< std::size_t >;
   };

   enum class small_enum : unsigned char
   {
   };

   struct small_struct
   {
      char value;
   };

   static_assert( read_pointer< std::byte > && read_pointer< char > && read_pointer< signed char > && read_pointer< unsigned char > && read_pointer< char8_t > );
   static_assert( !read_pointer< const char > && !read_pointer< volatile unsigned char > && !read_pointer< const std::byte > );
   static_assert( !read_pointer< int > && !read_pointer< bool > && !read_pointer< small_enum > && !read_pointer< small_struct > );
   static_assert( read_buffer< char ( & )[ 4 ] > );
   static_assert( read_buffer< std::string& > );
   static_assert( read_buffer< tao::pq::binary& > );
   static_assert( read_buffer< std::vector< unsigned char >& > );
   static_assert( read_buffer< std::array< signed char, 4 >& > );
   static_assert( read_buffer< std::span< char8_t, 4 > > );
   static_assert( read_buffer< std::span< std::byte > > );
   static_assert( !read_buffer< char* > );
   static_assert( !read_buffer< const std::string& > );
   static_assert( !read_buffer< std::string_view > );
   static_assert( !read_buffer< tao::pq::binary_view > );
   static_assert( !read_buffer< std::span< volatile char > > );
   static_assert( !read_buffer< std::span< small_enum > > );
   static_assert( !read_buffer< std::span< small_struct > > );
   static_assert( !read_buffer< std::vector< bool >& > );
   static_assert( !read_buffer< std::vector< int >& > );
   static_assert( !read_buffer< std::string > );
   static_assert( !read_buffer< tao::pq::binary > );
   static_assert( !read_buffer< std::array< char, 4 > > );

   template< typename T >
   concept writable = requires( tao::pq::large_object& object, T&& data ) {
      object.write( std::forward< T >( data ) );
   };

   struct byte_range
   {
      unsigned char bytes[ 3 ];

      auto begin() -> unsigned char*
      {
         return bytes;
      }
      auto end() -> unsigned char*
      {
         return bytes + 3;
      }
   };

   struct byte_buffer
   {
      auto data() const -> const char*
      {
         return "b\0c";
      }
      auto size() const -> std::size_t
      {
         return 3;
      }
   };

   struct dual_buffer : byte_range
   {
      auto data() -> unsigned char*
      {
         return bytes;
      }
      // std::size uses the const overload, std::ranges::size uses the mutable one.
      auto size() const -> std::size_t
      {
         return 2;
      }
      auto size() -> std::size_t
      {
         return 3;
      }
   };

   static_assert( read_buffer< byte_range& > && writable< byte_range& > && writable< byte_range > );
   static_assert( !writable< const byte_buffer& > );
   static_assert( std::ranges::contiguous_range< dual_buffer > && writable< dual_buffer& > );
   static_assert( writable< std::vector< unsigned char > > );
   static_assert( writable< std::span< const small_struct > > );
   static_assert( !writable< std::span< volatile char > > );
   static_assert( !writable< std::span< int > > );
   static_assert( !writable< std::vector< bool > > );

   static_assert( writable< char* > );
   static_assert( writable< const char* > );
   static_assert( writable< char ( & )[ 4 ] > );
   static_assert( writable< decltype( "abc" ) > );
   static_assert( writable< std::array< unsigned char, 4 > > );
   static_assert( writable< tao::pq::binary_view > );
   static_assert( !writable< int > );
   static_assert( !writable< std::byte* > );
   static_assert( !writable< volatile char* > );
   static_assert( !writable< std::vector< int > > );

   template< typename R, typename T >
   void test( const std::shared_ptr< tao::pq::connection >& connection, const T& data )
   {
      const auto transaction = connection->transaction();

      const auto oid = tao::pq::large_object::create( transaction );
      tao::pq::large_object lo( transaction, oid, std::ios_base::in | std::ios_base::out );
      lo.write( data );

      lo.seek( 0, std::ios_base::beg );

      const auto result = lo.read< R >( 10 );
      TEST_ASSERT( tao::pq::internal::compare( result, data ) );
   }

   template< typename Exception >
   void expect_exception( const auto& operation, const std::string_view detail = {} )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const Exception& e ) {
         TEST_ASSERT( typeid( e ) == typeid( Exception ) );
         TEST_ASSERT( std::string_view( e.what() ).contains( detail ) );
      }
   }

   template< typename Exception = std::logic_error >
   void check_rejected_io( tao::pq::large_object& object )
   {
      char byte = 'a';
      expect_exception< Exception >( [ & ] { std::ignore = object.read( &byte, 1 ); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.read< std::string >( 1 ); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.read< tao::pq::binary >( 1 ); } );
      expect_exception< Exception >( [ & ] { object.write( &byte, 1 ); } );
      expect_exception< Exception >( [ & ] { object.resize( 0 ); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.seek( 0, std::ios::beg ); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.tell(); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.read( nullptr, 0 ); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.read( std::span< unsigned char >{} ); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.read< std::string >( 0 ); } );
      expect_exception< Exception >( [ & ] { std::ignore = object.read< tao::pq::binary >( 0 ); } );
      expect_exception< Exception >( [ & ] { object.write( nullptr, 0 ); } );
   }

   void check_closed( tao::pq::large_object& object )
   {
      TEST_ASSERT( !object.is_open() );
      check_rejected_io( object );
   }

   template< typename Exception >
   void check_rejected( const std::shared_ptr< tao::pq::transaction >& tr, const std::string_view detail = {} )
   {
      using namespace tao::pq;
      const auto conn = tr ? tr->connection() : nullptr;
      if( conn ) {
         const auto unexpected = []( const auto&... ) { TEST_FAILED; };
         const auto logger = std::make_shared< tao::pq::log >();
         logger->large_object.create.before = unexpected;
         logger->large_object.remove.before = unexpected;
         logger->large_object.import_file.before = unexpected;
         logger->large_object.export_file.before = unexpected;
         logger->large_object.open.before = unexpected;
         conn->set_log_handler( logger );
      }
      expect_exception< Exception >( [ & ] { std::ignore = large_object::create( tr ); }, detail );
      expect_exception< Exception >( [ & ] { large_object::remove( tr, oid::invalid ); } );
      expect_exception< Exception >( [ & ] { std::ignore = large_object::import_file( tr, "" ); } );
      expect_exception< Exception >( [ & ] { large_object::export_file( tr, oid::invalid, "" ); } );
      expect_exception< Exception >( [ & ] { const large_object object( tr, oid::invalid, std::ios::in ); } );
      if( conn ) {
         conn->reset_log_handler();
      }
   }

   void check_transactions( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      check_rejected< std::invalid_argument >( nullptr );
      {
         const auto direct = conn.direct();
         check_rejected< std::logic_error >( direct );
         direct->execute( "BEGIN" );
         check_rejected< std::logic_error >( direct );
         direct->execute( "ROLLBACK" );
         const auto tr = direct->subtransaction();
         const auto id = large_object::create( tr );
         const auto child = tr->subtransaction();
         check_rejected< std::logic_error >( tr );
         {
            const large_object object( child, id, std::ios::in );
            TEST_ASSERT( object.tell() == 0 );
         }
         child->commit();
         check_rejected< std::logic_error >( child );
         large_object::remove( tr, id );
         tr->rollback();
         check_rejected< std::logic_error >( tr );
      }
      {
         const auto tr = conn.transaction();
         tr->send( "SELECT 42" );
         check_rejected< std::logic_error >( tr, "results are pending" );
         TEST_ASSERT( tr->get_result().as< int >() == 42 );

         const auto pl = tr->pipeline();
         check_rejected< std::logic_error >( tr, "current pipeline" );
         pl->finish();

         table_reader reader( tr, "COPY (SELECT 42) TO STDOUT" );
         check_rejected< std::logic_error >( tr );
         TEST_ASSERT( reader.as_container< std::vector< int > >() == std::vector< int >{ 42 } );
         tr->commit();
         check_rejected< std::logic_error >( tr );
      }
      {
         const auto tr = conn.transaction();
         tr->execute( "ROLLBACK" );
         check_rejected< std::logic_error >( tr, "no database transaction is active" );
         TEST_ASSERT( conn.is_idle() );
      }
      {
         const auto tr = conn.transaction();
         TEST_THROWS( tr->execute( "SELECT 1 / 0" ) );
         check_rejected< std::logic_error >( tr, "aborted" );
         tr->rollback();
         TEST_ASSERT( conn.is_idle() );
      }
   }

   void check_connection_loss( const std::string& info )
   {
      using namespace tao::pq;
      const auto conn = connection::create( info );
      const auto tr = conn->transaction();
      const auto id = large_object::create( tr );
      large_object object( tr, id, std::ios::in );
      const large_object automatic( tr, id, std::ios::in );
      conn->set_poll_callback( []( auto, auto ) { return poll::status::timeout; } );
      TEST_THROWS( tr->execute( "SELECT 1" ) );
      TEST_ASSERT( !conn->is_open() );
      TEST_ASSERT( !object.is_open() );
      expect_exception< connection_error >( [ & ] { tr->require_database_transaction(); } );
      check_rejected< connection_error >( tr );
      check_rejected_io< connection_error >( object );
      object.close();
      object.close();
   }

   void check_expired_close( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->large_object.close.before = []( const auto&, int ) { TEST_FAILED; };
      logger->large_object.destructor_close_failed = []( const auto& ) { TEST_FAILED; };
      conn.set_log_handler( logger );
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      const auto child = tr->subtransaction();
      {
         large_object object( child, id, std::ios::in );
         child->commit();
         check_closed( object );
      }
      large_object previous( tr, id, std::ios::in );
      {
         const large_object automatic( tr, id, std::ios::in );
         tr->commit();
      }
      {
         const auto next = conn.transaction();
         large_object object( next, id, std::ios::in );
         const large_object automatic( next, id, std::ios::in );
         check_closed( previous );
         previous.close();
         previous.close();
         TEST_ASSERT( object.tell() == 0 );
         next->rollback();
         check_closed( object );
         object.close();
      }
      {
         const auto manual = conn.transaction();
         large_object object( manual, id, std::ios::in );
         manual->execute( "ROLLBACK" );
         check_closed( object );
         object.close();
      }
      conn.reset_log_handler();
      const auto cleanup = conn.transaction();
      large_object::remove( cleanup, id );
      cleanup->commit();
   }

   void check_failed_close( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      large_object object( tr, id, std::ios::in );
      large_object::remove( tr, id );
      try {
         object.close();
         TEST_FAILED;
      }
      catch( const error& e ) {
         TEST_ASSERT( std::string_view( e.what() ).starts_with( "tao::pq::large_object::close() failed:" ) );
      }
      TEST_ASSERT( object.is_open() );
      check_rejected_io< std::logic_error >( object );
      tr->rollback();
      TEST_ASSERT( !object.is_open() );
      object.close();
   }

   void check_remove_after_close( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      std::optional< large_object > previous( std::in_place, tr, id, std::ios::in );
      previous->close();
      large_object::remove( tr, id );

      // PostgreSQL may reuse the descriptor immediately, even for a different object.
      const large_object replacement( tr, large_object::create( tr ), std::ios::in );
      previous.reset();
      TEST_ASSERT( replacement.tell() == 0 );
   }

   void check_busy_close( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      large_object object( tr, id, std::ios::in );
      const auto reject = [ & ] {
         TEST_ASSERT( object.is_open() );
         check_rejected_io( object );
         expect_exception< std::logic_error >( [ & ] { object.close(); } );
         TEST_ASSERT( object.is_open() );
      };
      unsigned failures = 0;
      const auto logger = std::make_shared< tao::pq::log >();
      logger->large_object.close.before = []( const auto&, int ) { TEST_FAILED; };
      const auto unexpected = []( const auto&... ) { TEST_FAILED; };
      logger->large_object.read.before = unexpected;
      logger->large_object.write.before = unexpected;
      logger->large_object.resize.before = unexpected;
      logger->large_object.seek.before = unexpected;
      logger->large_object.tell.before = unexpected;
      logger->large_object.destructor_close_failed = [ & ]( const auto& ) { ++failures; };
      conn.set_log_handler( logger );
      std::optional< large_object > automatic( std::in_place, tr, id, std::ios::in );
      const auto child = tr->subtransaction();
      reject();
      automatic.reset();
      TEST_ASSERT( child->execute( "SELECT 42" ).as< int >() == 42 );
      child->rollback();

      try {
         const large_object pending( tr, id, std::ios::in );
         tr->send( "SELECT 17" );
         reject();
         throw std::runtime_error( "unwind" );
      }
      catch( const std::runtime_error& e ) {
         TEST_ASSERT( std::string_view( e.what() ) == "unwind" );
      }
      TEST_ASSERT( tr->get_result().as< int >() == 17 );
      TEST_ASSERT( failures == 2 );
      const auto pl = tr->pipeline();
      reject();
      pl->finish();
      table_reader reader( tr, "COPY (SELECT 42) TO STDOUT" );
      reject();
      TEST_ASSERT( reader.as_container< std::vector< int > >() == std::vector< int >{ 42 } );
      conn.reset_log_handler();
      TEST_ASSERT( object.tell() == 0 );
      object.close();
      tr->rollback();
   }

   void check_moves( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      large_object source( tr, id, std::ios::in );
      TEST_ASSERT( source.seek( 7, std::ios::beg ) == 7 );
      large_object moved( std::move( source ) );
      TEST_ASSERT( moved.is_open() );
      check_closed( source );
      source.close();

      large_object target( tr, id, std::ios::in );
      const auto child = tr->subtransaction();
      expect_exception< std::logic_error >( [ & ] { target = std::move( moved ); } );
      TEST_ASSERT( target.is_open() && moved.is_open() );
      child->rollback();
      TEST_ASSERT( target.tell() == 0 );
      TEST_ASSERT( moved.tell() == 7 );

      auto& alias = moved;
      moved = std::move( alias );
      TEST_ASSERT( moved.tell() == 7 );
      target = std::move( moved );
      TEST_ASSERT( target.is_open() );
      check_closed( moved );
      TEST_ASSERT( target.tell() == 7 );
      target.close();
      check_closed( target );
   }

   void check_failed_read( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      // libpq reports this failure inside resize_and_overwrite. Throw only after it returns.
      large_object reader( tr, id, std::ios::in );
      large_object::remove( tr, id );
      expect_exception< error >( [ & ] { std::ignore = reader.read< std::string >( 1 ); } );
   }

   void check_failed_move_assignment( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      large_object source( tr, large_object::create( tr ), std::ios::in );
      TEST_ASSERT( source.seek( 7, std::ios::beg ) == 7 );

      const auto child = tr->subtransaction();
      const auto id = large_object::create( child );
      large_object target( child, id, std::ios::in );
      // Invalidate the destination to force lo_close() itself to fail.
      large_object::remove( child, id );
      expect_exception< error >( [ & ] { target = std::move( source ); } );
      check_rejected_io< std::logic_error >( target );
      child->rollback();

      TEST_ASSERT( source.tell() == 7 );
      target = std::move( source );
      TEST_ASSERT( target.tell() == 7 );
      check_closed( source );
   }

   void check_throwing_read_logger( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      large_object object( tr, large_object::create( tr ), std::ios::in | std::ios::out );
      object.write( "abc" );
      TEST_ASSERT( object.seek( 0, std::ios::beg ) == 0 );
      unsigned calls = 0;
      const auto fail = [ & ]( const auto&... ) {
         ++calls;
         throw std::runtime_error( "logging failed" );
      };
      const auto logger = std::make_shared< tao::pq::log >();
      logger->large_object.read.before = fail;
      logger->large_object.read.result = fail;
      conn.set_log_handler( logger );
      TEST_ASSERT( object.read< std::string >( 8 ) == "abc" );
      conn.reset_log_handler();
      TEST_ASSERT( calls == 2 );
      TEST_ASSERT( object.tell() == 3 );
   }

   void check_modes_and_positions( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      using ios = std::ios_base;
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      large_object object( tr, id, ios::out );
      object.write( "abc" );

      const auto unexpected = []( const auto&... ) { TEST_FAILED; };
      const auto logger = std::make_shared< tao::pq::log >();
      logger->large_object.open.before = unexpected;
      logger->large_object.seek.before = unexpected;
      logger->large_object.resize.before = unexpected;
      conn.set_log_handler( logger );
      const auto reject = [ & ]( const ios::openmode mode ) {
         expect_exception< std::invalid_argument >( [ & ] { const large_object invalid( tr, id, mode ); } );
      };
      reject( ios::openmode{} );
      reject( ios::binary );
      reject( ios::out | ios::app );
      reject( ios::in | ios::ate );
      reject( ios::in | ios::out | ios::trunc | ios::binary );
#ifdef __cpp_lib_ios_noreplace
      reject( ios::out | ios::noreplace );
#endif
      reject( ios::in | static_cast< ios::openmode >( 0x100 ) );
      expect_exception< std::invalid_argument >( [ & ] { object.seek( 0, static_cast< ios::seekdir >( 3 ) ); } );
      expect_exception< std::invalid_argument >( [ & ] { object.seek( -1, ios::beg ); } );
      expect_exception< std::invalid_argument >( [ & ] { object.resize( -1 ); } );
      conn.reset_log_handler();
      TEST_ASSERT( object.tell() == 3 );
      TEST_ASSERT( tr->execute( "SELECT 42" ).as< int >() == 42 );

      // INV_WRITE allows reading and leaves the existing contents intact.
      for( const auto mode : { ios::in, ios::out, ios::in | ios::out } ) {
         for( const auto flags : { mode, mode | ios::binary } ) {
            large_object reopened( tr, id, flags );
            TEST_ASSERT( reopened.is_open() );
            TEST_ASSERT( reopened.tell() == 0 );
            TEST_ASSERT( reopened.read< std::string >( 4 ) == "abc" );
         }
      }
      object.resize( 0 );
      TEST_ASSERT( object.seek( 0, ios::end ) == 0 );
   }

   void check_read_buffers( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      large_object object( tr, large_object::create( tr ), std::ios::in | std::ios::out );
      object.write( "a\0bc\0defgh\xff", 11 );
      object.seek( 0, std::ios::beg );

      char raw[ 3 ]{};
      TEST_ASSERT( object.read( raw ) == 3 );
      TEST_ASSERT( std::string_view( raw, 3 ) == std::string_view( "a\0b", 3 ) );
      std::string text( 3, '?' );
      TEST_ASSERT( object.read( text ) == 3 );
      TEST_ASSERT( text == std::string( "c\0d", 3 ) );
      std::array< signed char, 2 > bytes{};
      TEST_ASSERT( object.read( bytes ) == 2 );
      TEST_ASSERT( bytes == std::array< signed char, 2 >{ 'e', 'f' } );
      char8_t chars[] = u8"???";
      TEST_ASSERT( object.read( std::span( chars ).subspan< 1, 1 >() ) == 1 );
      TEST_ASSERT( std::u8string_view( chars ) == u8"?g?" );
      unsigned char byte = 0;
      TEST_ASSERT( object.read( &byte, 1 ) == 1 );
      TEST_ASSERT( byte == 'h' );
      std::vector< unsigned char > buffer( 3, 42 );
      TEST_ASSERT( object.read( buffer ) == 1 );
      TEST_ASSERT( object.read( buffer ) == 0 );
      TEST_ASSERT( buffer == std::vector< unsigned char >{ 0xff, 42, 42 } );

      const std::array payload{ std::byte{ 0 }, std::byte{ 0xff } };
      object.write( payload.data(), payload.size() );
      object.seek( -2, std::ios::end );
      std::array< std::byte, 2 > output{};
      TEST_ASSERT( object.read( std::span( output.data(), output.size() ) ) == output.size() );
      TEST_ASSERT( output == payload );
   }

   void check_buffers( tao::pq::connection& conn )
   {
      using namespace tao::pq;
      const auto tr = conn.transaction();
      const auto id = large_object::create( tr );
      large_object object( tr, id, std::ios::in | std::ios::out );
      object.write( "abc" );

      const auto unexpected = []( const auto&... ) { TEST_FAILED; };
      const auto logger = std::make_shared< tao::pq::log >();
      logger->large_object.read.before = unexpected;
      logger->large_object.write.before = unexpected;
      logger->large_object.import_file.before = unexpected;
      logger->large_object.export_file.before = unexpected;
      conn.set_log_handler( logger );
      char* missing = nullptr;
      std::byte* bytes = nullptr;
      unsigned char* null_buffer = nullptr;
      TEST_ASSERT( object.read( null_buffer, 0 ) == 0 );
      TEST_ASSERT( object.read( std::span< char >{} ) == 0 );
      TEST_ASSERT( object.read( nullptr, 0 ) == 0 );
      TEST_ASSERT( object.read( bytes, 0 ) == 0 );
      TEST_ASSERT( object.read( std::span< std::byte >{} ) == 0 );
      TEST_ASSERT( object.read< std::string >( 0 ).empty() );
      TEST_ASSERT( object.read< binary >( 0 ).empty() );
      object.write( nullptr, 0 );
      object.write( missing, 0 );
      object.write( binary_view{} );
      object.write( std::string_view{} );
      object.write( "" );

      expect_exception< std::invalid_argument >( [ & ] { std::ignore = object.read( nullptr, 1 ); } );
      expect_exception< std::invalid_argument >( [ & ] { std::ignore = object.read( bytes, 1 ); } );
      expect_exception< std::invalid_argument >( [ & ] { std::ignore = object.read( null_buffer, 1 ); } );
      expect_exception< std::invalid_argument >( [ & ] { object.write( nullptr, 1 ); } );
      expect_exception< std::invalid_argument >( [ & ] { object.write( bytes, 1 ); } );
      expect_exception< std::invalid_argument >( [ & ] { object.write( nullptr ); } );
      expect_exception< std::invalid_argument >( [ & ] { object.write( missing ); } );
      char raw[] = { 'd', 'e' };
      const auto reject_filename = [ & ]( auto&& filename ) {
         expect_exception< std::invalid_argument >( [ & ] { std::ignore = large_object::import_file( tr, filename ); } );
         expect_exception< std::invalid_argument >( [ & ] { large_object::export_file( tr, id, filename ); } );
      };
      const char padded_name[ 16 ] = "dummy.txt";
      reject_filename( missing );
      reject_filename( raw );
      reject_filename( padded_name );
      reject_filename( "x\0y" );
      reject_filename( std::string( "x\0y", 3 ) );
      reject_filename( std::string_view( "x\0y", 3 ) );
      expect_exception< std::invalid_argument >( [ & ] { object.write( raw ); } );
      expect_exception< std::invalid_argument >( [ & ] { object.write( "x\0y" ); } );
      conn.reset_log_handler();
      TEST_ASSERT( object.tell() == 3 );

      object.write( raw, sizeof( raw ) );
      char padded[ 8 ] = "f";
      padded[ 3 ] = 'x';
      object.write( padded );
      char* pointer = padded;
      object.write( pointer );
      object.write( std::string_view( "g\0h", 3 ) );
      object.write( std::array< char, 2 >{ 'i', '\0' } );
      object.write( "j\0k", 3 );
      object.write( byte_range{ { 'a', 0, 'z' } } );
      const byte_buffer buffer;
      object.write( buffer.data(), buffer.size() );
      dual_buffer both{ { { 'd', 0, 'x' } } };
      object.write( both );
      TEST_ASSERT( object.seek( 0, std::ios::beg ) == 0 );
      TEST_ASSERT( object.read< std::string >( 15 ) == std::string( "abcdeffg\0hi\0j\0k", 15 ) );
      TEST_ASSERT( object.read< std::string >( 32 ) == std::string( "a\0zb\0cd\0x", 9 ) );
   }

   void check_logging( const std::shared_ptr< tao::pq::connection >& connection )
   {
      using tao::pq::large_object;
      using tao::pq::oid;
      const auto tr = connection->transaction();
      tao::pq::log config;
      auto& hooks = config.large_object;
      std::vector< std::string > events;
      int descriptor = -1;
      oid created = oid::invalid;
      const auto record = [ & ]( const auto& c, const char* event ) {
         TEST_ASSERT( &c == connection.get() );
         events.emplace_back( event );
         throw std::runtime_error( "logging failed" );
      };
      hooks.create.before = [ & ]( auto& c, oid requested ) {
         TEST_ASSERT( requested == oid::invalid );
         record( c, "create" );
      };
      hooks.create.result = [ & ]( auto& c, oid id ) {
         created = id;
         record( c, "created" );
      };
      const auto mode = std::ios_base::in | std::ios_base::out | std::ios_base::binary;
      hooks.open.before = [ & ]( auto& c, oid id, auto flags ) {
         TEST_ASSERT( ( id == created ) && ( flags == mode ) );
         record( c, "open" );
      };
      hooks.open.result = [ & ]( auto& c, int fd ) {
         TEST_ASSERT( fd >= 0 );
         descriptor = fd;
         record( c, "opened" );
      };
      const auto expect_result = [ & ]( const char* event, std::int64_t expected ) {
         return [ &, event, expected ]( auto& c, auto result ) {
            TEST_ASSERT( result == expected );
            record( c, event );
         };
      };
      hooks.write.before = [ & ]( auto& c, int fd, std::size_t bytes ) {
         TEST_ASSERT( ( fd == descriptor ) && ( bytes == 5 ) );
         record( c, "write" );
      };
      hooks.write.result = expect_result( "written", 5 );
      hooks.resize.before = [ & ]( auto& c, int fd, std::int64_t size ) {
         TEST_ASSERT( ( fd == descriptor ) && ( size == 3 ) );
         record( c, "resize" );
      };
      hooks.resize.result = expect_result( "resized", 0 );
      hooks.seek.before = [ & ]( auto& c, int fd, std::int64_t offset, auto whence ) {
         TEST_ASSERT( ( fd == descriptor ) && ( offset == -2 ) && ( whence == std::ios_base::end ) );
         record( c, "seek" );
      };
      hooks.seek.result = expect_result( "position", 1 );
      hooks.tell.before = [ & ]( auto& c, int fd ) {
         TEST_ASSERT( fd == descriptor );
         record( c, "tell" );
      };
      hooks.tell.result = expect_result( "position", 1 );
      hooks.read.before = [ & ]( auto& c, int fd, std::size_t bytes ) {
         TEST_ASSERT( ( fd == descriptor ) && ( bytes == 10 ) );
         record( c, "read" );
      };
      hooks.read.result = expect_result( "short read", 2 );
      hooks.close.before = [ & ]( auto& c, int fd ) {
         TEST_ASSERT( fd == descriptor );
         record( c, "close" );
      };
      hooks.close.result = expect_result( "closed", 0 );
      hooks.remove.before = [ & ]( auto& c, oid id ) {
         TEST_ASSERT( id == created );
         record( c, "remove" );
      };
      hooks.remove.result = expect_result( "removed", 1 );
      connection->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      const auto id = large_object::create( tr );
      TEST_ASSERT( created == id );
      {
         large_object lo( tr, id, mode );
         lo.write( "hello" );
         lo.resize( 3 );
         TEST_ASSERT( lo.seek( -2, std::ios_base::end ) == 1 );
         TEST_ASSERT( lo.tell() == 1 );
         TEST_ASSERT( lo.read< std::string >( 10 ) == "el" );
         hooks.read.result = expect_result( "eof", 0 );
         connection->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
         TEST_ASSERT( lo.read( 10 ).empty() );
         lo.close();
         lo.close();
      }
      TEST_ASSERT( events == std::vector< std::string >{ "create", "created", "open", "opened", "write", "written", "resize", "resized", "seek", "position", "tell", "position", "read", "short read", "read", "eof", "close", "closed" } );
      events.clear();
      hooks.tell.result = expect_result( "tell failed", -1 );
      hooks.close.result = expect_result( "close failed", -1 );
      hooks.destructor_close_failed = [ & ]( const large_object& ) {
         TEST_ASSERT( std::current_exception() );
         events.emplace_back( "cleanup failed" );
         throw std::runtime_error( "logging failed" );
      };
      connection->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
      const auto child = tr->subtransaction();
      {
         large_object lo( child, id, mode );
         large_object moved( std::move( lo ) );
         large_object::remove( child, id );
         TEST_THROWS( moved.tell() );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "open", "opened", "remove", "removed", "tell", "tell failed", "cleanup failed" } );
      child->rollback();
      events.clear();
      {
         const large_object lo( tr, id, mode );
         large_object::remove( tr, id );
      }
      TEST_ASSERT( events == std::vector< std::string >{ "open", "opened", "remove", "removed", "close", "close failed", "cleanup failed" } );
      connection->reset_log_handler();
   }

   void run()
   {
      const auto info = tao::pq::internal::test_database();
      const auto connection = tao::pq::connection::create( info );
      check_transactions( *connection );
      check_connection_loss( info );
      check_expired_close( *connection );
      check_failed_close( *connection );
      check_remove_after_close( *connection );
      check_busy_close( *connection );
      check_moves( *connection );
      check_failed_move_assignment( *connection );
      check_failed_read( *connection );
      check_throwing_read_logger( *connection );
      check_modes_and_positions( *connection );
      check_read_buffers( *connection );
      check_buffers( *connection );
      check_logging( connection );

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object lo( transaction, oid, std::ios_base::in | std::ios_base::out );
         tao::pq::large_object lo2 = std::move( lo );
         TEST_ASSERT( lo2.tell() == 0 );
         lo = std::move( lo2 );
         TEST_ASSERT( lo.tell() == 0 );
         lo.resize( 42 );
         TEST_ASSERT( lo.seek( 20, std::ios_base::beg ) == 20 );
         TEST_ASSERT( lo.tell() == 20 );
         TEST_ASSERT( lo.seek( -20, std::ios_base::end ) == 22 );
         TEST_ASSERT( lo.tell() == 22 );
         TEST_ASSERT( lo.seek( 5, std::ios_base::cur ) == 27 );
         TEST_ASSERT( lo.tell() == 27 );
         TEST_ASSERT( lo.seek( -7, std::ios_base::cur ) == 20 );
         TEST_ASSERT( lo.tell() == 20 );
         expect_exception< tao::pq::error >( [ & ] { lo.seek( -60, std::ios_base::end ); } );
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object lo( transaction, oid, std::ios_base::in | std::ios_base::out );
         std::string data( 4096, 'x' );
         data[ 2048 ] = '\0';
         lo.write( data );
         TEST_ASSERT( lo.seek( 0, std::ios_base::beg ) == 0 );
         TEST_ASSERT( lo.read< std::string >( 0 ).empty() );
         TEST_ASSERT( lo.read< std::string >( data.size() + 1 ) == data );
         TEST_ASSERT( lo.read< std::string >( 1 ).empty() );

         TEST_ASSERT( lo.seek( 0, std::ios_base::beg ) == 0 );
         TEST_ASSERT( lo.read< tao::pq::binary >( 0 ).empty() );
         static_assert( std::same_as< decltype( lo.read( 1 ) ), tao::pq::binary > );
         TEST_ASSERT( lo.read( data.size() + 1 ) == tao::pq::to_binary( data ) );
         TEST_ASSERT( lo.read< tao::pq::binary >( 1 ).empty() );

         TEST_ASSERT( lo.seek( 2047, std::ios_base::beg ) == 2047 );
         TEST_ASSERT( lo.read( std::span< std::byte >{} ) == 0 );
         std::array< std::byte, 5 > buffer{};
         buffer.fill( std::byte{ 0xff } );
         TEST_ASSERT( lo.read( std::span( buffer ).subspan< 1, 3 >() ) == 3 );
         TEST_ASSERT( buffer == std::array< std::byte, 5 >{ std::byte{ 0xff }, std::byte{ 'x' }, std::byte{ 0 }, std::byte{ 'x' }, std::byte{ 0xff } } );

         TEST_ASSERT( lo.seek( -2, std::ios_base::end ) == 4094 );
         tao::pq::binary bytes( 3, std::byte{ 0xff } );
         TEST_ASSERT( lo.read( bytes ) == 2 );
         TEST_ASSERT( lo.read( bytes ) == 0 );
         TEST_ASSERT( bytes == tao::pq::binary{ std::byte{ 'x' }, std::byte{ 'x' }, std::byte{ 0xff } } );
      }

      test< std::string >( connection, std::string( "hello" ) );
      test< std::string >( connection, std::string_view( "hello" ) );

      test< tao::pq::binary >( connection, tao::pq::to_binary( "nice!" ) );
      test< tao::pq::binary >( connection, tao::pq::to_binary_view( "nice!" ) );

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object lo( transaction, oid, std::ios_base::in );
         try {
            lo.write( "abc" );
            TEST_FAILED;
         }
         catch( const tao::pq::error& e ) {
            TEST_ASSERT( typeid( e ) == typeid( tao::pq::error ) );
            TEST_ASSERT( std::string_view( e.what() ).starts_with( "tao::pq::large_object::write() failed:" ) );
         }
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object lo( transaction, oid, std::ios_base::in | std::ios_base::out );
         const auto log = std::make_shared< tao::pq::log >();
         log->large_object.read.before = []( const auto&, int, std::size_t ) { TEST_FAILED; };
         log->large_object.write.before = []( const auto&, int, std::size_t ) { TEST_FAILED; };
         connection->set_log_handler( log );
         // A container length error or allocation failure must not satisfy this test.
         const auto check_oversized = []( const auto& transfer ) {
            try {
               transfer();
               TEST_FAILED;
            }
            catch( const std::length_error& e ) {
               TEST_ASSERT( std::string_view( e.what() ).contains( "large object transfer size" ) );
            }
         };
         constexpr auto limit = static_cast< std::size_t >( std::numeric_limits< int >::max() );
         char buffer = 'a';
         unsigned char byte = 'b';
         for( const auto size : { limit + 1, std::numeric_limits< std::size_t >::max() } ) {
            check_oversized( [ & ] { std::ignore = lo.read< tao::pq::binary >( size ); } );
            check_oversized( [ & ] { std::ignore = lo.read< std::string >( size ); } );
            check_oversized( [ & ] { std::ignore = lo.read( &buffer, size ); } );
            check_oversized( [ & ] { std::ignore = lo.read( &byte, size ); } );
            check_oversized( [ & ] { lo.write( &buffer, size ); } );
            check_oversized( [ & ] { lo.write( &byte, size ); } );
         }
         connection->reset_log_handler();
         TEST_ASSERT( lo.tell() == 0 );
         lo.write( &buffer, 0 );
         lo.write( &byte, 1 );
         TEST_ASSERT( lo.seek( 0, std::ios_base::beg ) == 0 );
         TEST_ASSERT( lo.read( &buffer, 1 ) == 1 );
         TEST_ASSERT( buffer == 'b' );
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object lo( transaction, oid, std::ios_base::in | std::ios_base::out );
         lo.close();
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         const tao::pq::large_object lo( transaction, oid, std::ios_base::in | std::ios_base::out );
         tao::pq::large_object::remove( transaction, oid );
         TEST_THROWS( lo.tell() );
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object::remove( transaction, oid );
         TEST_ASSERT( tao::pq::large_object::create( transaction, oid ) == oid );
         TEST_THROWS( tao::pq::large_object::create( transaction, oid ) );
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object::remove( transaction, oid );
         TEST_THROWS( tao::pq::large_object::remove( transaction, oid ) );
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         tao::pq::large_object::remove( transaction, oid );
         TEST_THROWS( tao::pq::large_object( transaction, oid, std::ios_base::in | std::ios_base::out ) );
      }

      {
         const auto transaction = connection->transaction();
         const auto oid = tao::pq::large_object::create( transaction );
         std::filesystem::create_directory( "build" );
         char input[ 32 ] = "build/large_object.tmp";
         std::string filename = input;
         {
            tao::pq::large_object object( transaction, oid, std::ios_base::out );
            object.write( "snapshot" );
         }
         const auto log = std::make_shared< tao::pq::log >();
         std::vector< std::string > events;
         tao::pq::oid imported = tao::pq::oid::invalid;
         log->large_object.export_file.before = [ & ]( auto&, auto id ) {
            TEST_ASSERT( id == oid );
            events.emplace_back( "export" );
         };
         log->large_object.export_file.result = [ & ]( auto&, int result ) {
            events.emplace_back( std::to_string( result ) );
         };
         log->large_object.import_file.before = [ & ]( auto&, auto requested ) {
            TEST_ASSERT( requested == tao::pq::oid::invalid );
            events.emplace_back( "import" );
         };
         log->large_object.import_file.result = [ & ]( auto&, auto id ) {
            imported = id;
            events.emplace_back( "import result" );
         };
         connection->set_log_handler( log );
         tao::pq::large_object::export_file( transaction, oid, static_cast< std::string&& >( filename ) );
         const auto oid2 = tao::pq::large_object::import_file( transaction, input );
         TEST_ASSERT( std::filesystem::remove( filename ) );
         TEST_ASSERT( oid != oid2 );
         TEST_ASSERT( imported == oid2 );
         TEST_ASSERT( ( filename == "build/large_object.tmp" ) && ( std::string_view( input ) == filename ) );
         TEST_ASSERT( tao::pq::large_object( transaction, oid2, std::ios_base::in ).read< std::string >( 8 ) == "snapshot" );
         TEST_THROWS( tao::pq::large_object::export_file( transaction, oid, "" ) );
         TEST_THROWS( tao::pq::large_object::import_file( transaction, "" ) );
         TEST_ASSERT( imported == tao::pq::oid::invalid );
         TEST_ASSERT( events == std::vector< std::string >{ "export", "1", "import", "import result", "export", "-1", "import", "import result" } );
         connection->reset_log_handler();
         const std::string_view path( "build/large_object.tmp.suffix", filename.size() );
         tao::pq::large_object::export_file( transaction, oid, path );
         TEST_ASSERT( tao::pq::large_object::import_file( transaction, path ) != tao::pq::oid::invalid );
         TEST_ASSERT( std::filesystem::remove( filename ) );
      }

      {
         const auto transaction = connection->transaction();
         TEST_THROWS( tao::pq::large_object::import_file( transaction, "" ) );
      }
   }

}  // namespace

auto main() -> int
{
   return tao::pq::internal::run_test( run );
}
