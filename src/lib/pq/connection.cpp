// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection.hpp>

#include <cassert>
#include <chrono>
#include <format>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/connection_parameters.hpp>
#include <tao/pq/connection_status.hpp>
#include <tao/pq/error_context_visibility.hpp>
#include <tao/pq/error_verbosity.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/poll.hpp>
#include <tao/pq/transaction.hpp>
#include <tao/pq/transaction_status.hpp>

namespace tao::pq
{
   namespace internal
   {
      callback_guard::callback_guard( const connection& c ) noexcept
         : m_active( c.m_dispatching ),
           m_previous( std::exchange( m_active, true ) )
      {}

      nonblocking_guard::nonblocking_guard( std::shared_ptr< connection > c ) noexcept
         : m_connection( std::move( c ) ),
           m_previous( m_connection && std::exchange( m_connection->m_nonblocking_cleanup, true ) )
      {}

      nonblocking_guard::~nonblocking_guard()
      {
         if( m_connection ) {
            m_connection->m_nonblocking_cleanup = m_previous;
         }
      }
   }  // namespace internal

   auto connection::connect( const connection_parameters& parameters, decltype( &PQconnectdbParams ) open_connection ) -> PGconn*
   {
      std::vector< const char* > keywords;
      std::vector< const char* > values;
      keywords.reserve( parameters.size() + 1 );
      values.reserve( parameters.size() + 1 );
      for( const auto& entry : parameters.m_entries ) {
         keywords.push_back( entry.m_keyword.c_str() );
         values.push_back( entry.m_value.c_str() );
      }
      keywords.push_back( nullptr );
      values.push_back( nullptr );
      // A dbname is always a literal database name, even if it looks like conninfo.
      return open_connection( keywords.data(), values.data(), 0 );
   }

   connection::connection( const private_key /*unused*/, const char* connection_info )
      : m_pgconn( PQconnectdb( connection_info ), &PQfinish ),
        m_poll( internal::poll )
   {
      initialize();
   }

   connection::connection( const private_key /*unused*/, const connection_parameters& parameters )
      : m_pgconn( connect( parameters, &PQconnectdbParams ), &PQfinish ),
        m_poll( internal::poll )
   {
      initialize();
   }

   connection::connection( const private_key /*unused*/, std::unique_ptr< PGconn, decltype( &PQfinish ) > pgconn, const std::chrono::steady_clock::time_point created_at )
      : m_created_at( created_at ),
        m_pgconn( std::move( pgconn ) ),
        m_poll( internal::poll )
   {
      initialize();
   }

   void connection::initialize()
   {
      if( !is_open() ) {
         throw pq::connection_error( error_message_raw() );
      }

      for( const auto* name : { "server_encoding", "client_encoding" } ) {
         const auto* value = PQparameterStatus( m_pgconn.get(), name );
         if( !value || ( std::string_view( value ) != "UTF8" ) ) {
            throw pq::connection_error( std::format( "taoPQ requires {} = UTF8 (reported: {})", name, value ? value : "unknown" ) );
         }
      }

      m_default_receiver = PQsetNoticeReceiver( m_pgconn.get(), nullptr, nullptr );
      if( PQsetnonblocking( m_pgconn.get(), 1 ) != 0 ) {
         throw pq::connection_error( internal::libpq_error_message( "PQsetnonblocking()", error_message_raw() ) );  // LCOV_EXCL_LINE
      }
   }

   auto connection::create( const connection_parameters& parameters ) -> std::shared_ptr< connection >
   {
      return std::make_shared< connection >( private_key(), parameters );
   }

   auto connection::create( const std::initializer_list< connection_parameters::entry > entries ) -> std::shared_ptr< connection >
   {
      return create( connection_parameters( entries ) );
   }

   auto connection::finish_connect( connection_attempt attempt, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
   {
      auto c = std::make_shared< connection >( private_key(), attempt.finish_native( deadline ), attempt.m_created_at );
      c->set_deadline( deadline );
      internal::check_connect_deadline( deadline );
      return c;
   }

   auto connection::create( const connection_parameters& parameters, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
   {
      internal::check_connect_deadline( deadline );
      return finish_connect( connect_start( parameters ), deadline );
   }

   auto connection::create( const std::initializer_list< connection_parameters::entry > entries, const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< connection >
   {
      internal::check_connect_deadline( deadline );
      return finish_connect( connect_start( entries ), deadline );
   }

   auto connection::connect_start_impl( const char* connection_info ) -> connection_attempt
   {
      const auto start = std::chrono::steady_clock::now();
      return connection_attempt( PQconnectStart( connection_info ), start );
   }

   auto connection::connect_start( const connection_parameters& parameters ) -> connection_attempt
   {
      const auto start = std::chrono::steady_clock::now();
      return connection_attempt( connect( parameters, &PQconnectStartParams ), start );
   }

   auto connection::connect_start( const std::initializer_list< connection_parameters::entry > entries ) -> connection_attempt
   {
      return connect_start( connection_parameters( entries ) );
   }

   void connection::close()
   {
      if( m_dispatching ) {
         throw std::logic_error( "cannot close the connection during a callback" );
      }
      invalidate();
   }

   void connection::invalidate() noexcept
   {
      if( m_pgconn ) {
         m_partial_result.reset();
         m_pipeline.reset();
         m_pgconn.reset();
         internal::connection_log( *this ).invoke( &log::connection_t::invalidated, *this );
      }
   }

   auto connection::current_owner_description() const noexcept -> std::string_view
   {
      assert( m_current_query );
      const auto* owner = m_current_query->m_owner;
      if( !owner ) {
         return "pipeline";
      }
      switch( owner->m_kind ) {
         case pq::transaction::kind::direct:
            return "direct transaction";
         case pq::transaction::kind::top_level:
            return "database transaction";
         case pq::transaction::kind::savepoint:
            return "savepoint";
         case pq::transaction::kind::copy_guard:
            return "COPY transfer";
      }
      std::unreachable();
   }

   auto connection::command_state::description() const noexcept -> std::string_view
   {
      if( pipelined ) {
         return "pipeline mode is active";
      }
      switch( transaction ) {
         case pq::transaction_status::idle:
            return "no database transaction is active";
         case pq::transaction_status::active:
            return "results are pending";
         case pq::transaction_status::in_transaction:
            return "a database transaction is already active";
         case pq::transaction_status::error:
            return "the database transaction is aborted";
         case pq::transaction_status::unknown:
            return "the database transaction status is unknown";
      }
      std::unreachable();
   }

   void connection::check_protocol_access() const
   {
      switch( m_exclusive_operation ) {
         case exclusive_operation_kind::none:
            break;
         case exclusive_operation_kind::transaction:
            throw std::logic_error( "connection reserved by a nonblocking transaction operation" );
         case exclusive_operation_kind::prepared_statement:
            throw std::logic_error( "connection reserved by a nonblocking prepared statement operation" );
         case exclusive_operation_kind::query:
            throw std::logic_error( "connection reserved by a nonblocking query" );
         case exclusive_operation_kind::copy:
            throw std::logic_error( "connection reserved by a nonblocking COPY transfer" );
      }
      if( m_dispatching ) {
         throw std::logic_error( "cannot access the connection protocol during a callback" );
      }
   }

   void connection::begin_exclusive_operation( const exclusive_operation_kind kind ) noexcept
   {
      assert( m_exclusive_operation == exclusive_operation_kind::none );
      assert( kind != exclusive_operation_kind::none );
      m_exclusive_operation = kind;
   }

   void connection::end_exclusive_operation() noexcept
   {
      assert( m_exclusive_operation != exclusive_operation_kind::none );
      m_exclusive_operation = exclusive_operation_kind::none;
   }

   auto connection::error_message_raw() const noexcept -> const char*
   {
      // A failed PGconn can still carry the diagnostic for the failure.
      return m_pgconn ? PQerrorMessage( m_pgconn.get() ) : "";
   }

   auto connection::error_message() const -> std::string
   {
      return error_message_raw();
   }

   void connection::set_error_verbosity( const pq::error_verbosity value )
   {
      switch( value ) {
         case pq::error_verbosity::terse:
         case pq::error_verbosity::default_verbosity:
         case pq::error_verbosity::verbose:
         case pq::error_verbosity::sqlstate:
            break;

         default:
            throw std::invalid_argument( "invalid error verbosity" );
      }
      if( m_pgconn ) {
         PQsetErrorVerbosity( m_pgconn.get(), static_cast< PGVerbosity >( value ) );
      }
      m_error_verbosity = value;
   }

   void connection::reset_error_verbosity() noexcept
   {
      if( m_pgconn ) {
         PQsetErrorVerbosity( m_pgconn.get(), PQERRORS_DEFAULT );
      }
      m_error_verbosity = pq::error_verbosity::default_verbosity;
   }

   void connection::set_error_context_visibility( const pq::error_context_visibility value )
   {
      switch( value ) {
         case pq::error_context_visibility::never:
         case pq::error_context_visibility::errors:
         case pq::error_context_visibility::always:
            break;

         default:
            throw std::invalid_argument( "invalid error context visibility" );
      }
      if( m_pgconn ) {
         PQsetErrorContextVisibility( m_pgconn.get(), static_cast< PGContextVisibility >( value ) );
      }
      m_error_context_visibility = value;
   }

   void connection::reset_error_context_visibility() noexcept
   {
      if( m_pgconn ) {
         PQsetErrorContextVisibility( m_pgconn.get(), PQSHOW_CONTEXT_ERRORS );
      }
      m_error_context_visibility = pq::error_context_visibility::errors;
   }

   auto connection::status() const noexcept -> connection_status
   {
      return static_cast< connection_status >( PQstatus( m_pgconn.get() ) );
   }

   auto connection::backend_pid() const noexcept -> int
   {
      return is_open() ? PQbackendPID( m_pgconn.get() ) : 0;
   }

   auto connection::server_version() const noexcept -> int
   {
      return is_open() ? PQserverVersion( m_pgconn.get() ) : 0;
   }

   auto connection::protocol_version() const noexcept -> int
   {
      return is_open() ? PQprotocolVersion( m_pgconn.get() ) : 0;
   }

   auto connection::ssl_in_use() const noexcept -> bool
   {
      return is_open() && ( PQsslInUse( m_pgconn.get() ) != 0 );
   }

   auto connection::ssl_attribute_impl( const char* name ) const -> std::optional< std::string >
   {
      if( is_open() ) {
         if( const auto* value = PQsslAttribute( m_pgconn.get(), name ) ) {
            return value;
         }
      }
      return std::nullopt;
   }

   auto connection::ssl_attribute_names() const -> std::vector< std::string >
   {
      std::vector< std::string > names;
      if( is_open() ) {
         for( auto p = PQsslAttributeNames( m_pgconn.get() ); p && *p; ++p ) {
            names.emplace_back( *p );
         }
      }
      return names;
   }

   namespace
   {
      [[nodiscard]] auto connection_text( const connection& c, const auto get ) -> std::string
      {
         const auto* value = c.is_open() ? get( c.underlying_raw_ptr() ) : nullptr;
         return value ? value : "";
      }
   }  // namespace

   auto connection::database() const -> std::string
   {
      return connection_text( *this, PQdb );
   }

   auto connection::user() const -> std::string
   {
      return connection_text( *this, PQuser );
   }

   auto connection::host() const -> std::string
   {
      return connection_text( *this, PQhost );
   }

   auto connection::host_address() const -> std::string
   {
      return connection_text( *this, PQhostaddr );
   }

   auto connection::port() const -> std::string
   {
      return connection_text( *this, PQport );
   }

   auto connection::parameter_status_impl( const char* name ) const -> std::optional< std::string >
   {
      if( is_open() ) {
         if( const auto* value = PQparameterStatus( m_pgconn.get(), name ) ) {
            return value;
         }
      }
      return std::nullopt;
   }

   auto connection::transaction_status() const noexcept -> pq::transaction_status
   {
      return static_cast< pq::transaction_status >( PQtransactionStatus( m_pgconn.get() ) );
   }

   auto connection::escape_identifier( const std::string_view identifier ) const -> std::unique_ptr< char, decltype( &PQfreemem ) >
   {
      check_protocol_access();
      if( !is_open() ) {
         throw connection_error( "cannot quote identifier on a closed connection" );
      }
      std::unique_ptr< char, decltype( &PQfreemem ) > buffer( PQescapeIdentifier( m_pgconn.get(), identifier.data(), identifier.size() ), &PQfreemem );
      if( !buffer ) {
         throw pq::error( internal::libpq_error_message( "PQescapeIdentifier()", error_message_raw() ) );
      }
      return buffer;
   }

   auto connection::quote_identifier_impl( const std::span< const std::string_view > identifiers ) const -> std::string
   {
      std::string result;
      for( const auto identifier : identifiers ) {
         if( !result.empty() ) {
            result += '.';
         }
         result += escape_identifier( identifier ).get();
      }
      return result;
   }

   auto connection::password_impl( const char* passwd, const char* user, const char* algorithm ) -> std::string
   {
      const std::unique_ptr< char, decltype( &PQfreemem ) > buffer( PQencryptPasswordConn( m_pgconn.get(), passwd, user, algorithm ), &PQfreemem );
      if( !buffer ) {
         throw pq::error( internal::libpq_error_message( "PQencryptPasswordConn()", error_message_raw() ) );
      }
      return buffer.get();
   }

}  // namespace tao::pq
