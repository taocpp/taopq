// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection_pool.hpp>

#include <cassert>
#include <chrono>
#include <format>
#include <functional>
#include <initializer_list>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/connection_parameters.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/poll.hpp>

namespace tao::pq
{
   namespace
   {
      void check_checkout_deadline( const std::optional< std::chrono::steady_clock::time_point > deadline )
      {
         if( deadline && ( std::chrono::steady_clock::now() >= *deadline ) ) {
            throw timeout_reached( "connection pool checkout deadline expired" );
         }
      }
   }  // namespace

   struct connection_pool::deleter final
   {
      std::weak_ptr< connection_pool > m_pool;
      bool needs_reset = false;

      [[nodiscard]] static auto get( const std::shared_ptr< pq::connection >& c ) -> deleter&
      {
         if( auto* d = std::get_deleter< deleter >( c ) ) {
            return *d;
         }
         throw std::logic_error( "connection has no pool deleter" );
      }

      void operator()( pq::connection* item ) const noexcept
      {
         std::unique_ptr< pq::connection > up( item );
         if( const auto p = m_pool.lock() ) {
            p->return_connection( std::move( up ) );
            p->notify_change();
         }
      }
   };

   // Declare before reservations so callbacks see the completed operation,
   // including released capacity when creation throws.
   struct connection_pool::change_notification
   {
      const connection_pool& owner;
      bool changed = false;

      explicit change_notification( const connection_pool& pool ) noexcept
         : owner( pool )
      {}

      change_notification( const change_notification& ) = delete;
      change_notification( change_notification&& ) = delete;
      void operator=( const change_notification& ) = delete;
      void operator=( change_notification&& ) = delete;

      ~change_notification()
      {
         if( changed ) {
            owner.notify_change();
         }
      }
   };

   // A reservation counts an entry while it is outside the idle list and
   // not yet borrowed. Reserve and commit under the pool lock. Failure
   // releases the slot automatically after the candidate has been destroyed.
   class connection_pool::reservation
   {
      connection_pool& m_owner;
      std::size_t* m_count = nullptr;

   public:
      explicit reservation( connection_pool& owner ) noexcept
         : m_owner( owner )
      {}

      reservation( const reservation& ) = delete;
      reservation( reservation&& ) = delete;
      void operator=( const reservation& ) = delete;
      void operator=( reservation&& ) = delete;

      ~reservation()
      {
         cancel();
      }

      void cancel() noexcept
      {
         if( m_count ) {
            const std::lock_guard lock( m_owner.m_mutex );
            release();
         }
      }

      void reserve( std::size_t& count ) noexcept
      {
         m_count = &count;
         ++count;
      }

      void release() noexcept
      {
         --*m_count;
         m_count = nullptr;
      }
   };

   connection_pool::connection_pool( const private_key /*unused*/, configuration connection_info, connection_pool_options options )
      : m_connection_info( std::move( connection_info ) ),
        m_options( std::move( options ) ),
        m_poll( internal::poll )
   {
      if( ( m_options.reset != session_reset::preserve ) && ( m_options.reset != session_reset::discard_all ) ) {
         throw std::invalid_argument( "invalid pool session reset policy" );
      }
      if( m_options.max_connections == 0 ) {
         throw std::invalid_argument( "max_connections must be positive" );
      }
      if( m_options.max_connections && ( m_options.max_idle_connections > m_options.max_connections ) ) {
         throw std::invalid_argument( "max_idle_connections exceeds max_connections" );
      }
   }

   auto connection_pool::create( const connection_parameters& parameters, connection_pool_options options ) -> std::shared_ptr< connection_pool >
   {
      return std::make_shared< connection_pool >( private_key(), parameters, std::move( options ) );
   }

   auto connection_pool::create( const std::initializer_list< connection_parameters::entry > entries, connection_pool_options options ) -> std::shared_ptr< connection_pool >
   {
      return std::make_shared< connection_pool >( private_key(), connection_parameters( entries ), std::move( options ) );
   }

   auto connection_pool::statistics_unlocked() const noexcept -> connection_pool_statistics
   {
      return { m_idle.size(), m_borrowed, m_creating, m_processing };
   }

   auto connection_pool::idle_space_unlocked() const noexcept -> bool
   {
      return !m_options.max_idle_connections || ( ( m_idle.size() + m_adding ) < *m_options.max_idle_connections );
   }

   auto connection_pool::capacity_available_unlocked() const noexcept -> bool
   {
      return !m_options.max_connections || ( statistics_unlocked().total() < *m_options.max_connections );
   }

   auto connection_pool::reuse_error( const pq::connection& c, const bool needs_reset ) noexcept -> std::string_view
   {
      if( c.m_discard_on_return ) {
         return "connection marked for discard";
      }
      if( const auto reason = c.protocol_rejection_reason( needs_reset ); !reason.empty() ) {
         return reason;
      }
      if( PQisnonblocking( c.underlying_raw_ptr() ) != 1 ) {
         return "libpq nonblocking mode is disabled";
      }
      const auto* encoding = PQparameterStatus( c.underlying_raw_ptr(), "client_encoding" );
      if( !encoding || ( std::string_view( encoding ) != "UTF8" ) ) {
         return "client encoding must be UTF8";
      }
      return {};
   }

   auto connection_pool::validation_error( const pq::connection& c, const bool needs_reset ) const noexcept -> std::string_view
   {
      if( const auto reason = reuse_error( c, needs_reset ); !reason.empty() ) {
         return reason;
      }
      try {
         if( m_options.validate && !m_options.validate( c ) ) {
            return "validation callback rejected the connection";
         }
      }
      catch( ... ) {
         internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::validation_failed, *this, c );
         return "validation callback threw an exception";
      }
      return {};
   }

   void connection_pool::reset_handlers_and_diagnostics( pq::connection& c ) noexcept
   {
      c.reset_notice_handler();
      c.m_notice_exception = nullptr;
      c.reset_notification_handler();
      c.m_notification_handlers.clear();
      c.m_notification_exception = nullptr;
      c.reset_error_verbosity();
      c.reset_error_context_visibility();
   }

   void connection_pool::prepare_for_idle( pq::connection& c ) noexcept
   {
      reset_handlers_and_diagnostics( c );
      c.reset_deadline();
      c.reset_timeout();
      c.reset_log_handler();
      c.m_poll = internal::poll;
   }

   void connection_pool::log_discard( const pq::connection& c ) const noexcept
   {
      internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::discard, *this, c );
   }

   void connection_pool::notify_change() const noexcept
   {
      if( m_options.on_change ) {
         try {
            m_options.on_change();
         }
         catch( ... ) {
            internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::on_change_failed, *this );
         }
      }
   }

   struct connection_pool::checkout_settings
   {
      std::optional< std::chrono::milliseconds > timeout;
      std::function< poll::callback > poll;
      std::shared_ptr< const pq::log > logger;
   };

   void connection_pool::configure( pq::connection& c, checkout_settings&& settings )
   {
      c.reset_deadline();
      c.m_timeout = settings.timeout;
      c.set_poll_callback( std::move( settings.poll ) );
      c.set_log_handler( std::move( settings.logger ) );
   }

   auto connection_pool::connection() -> std::shared_ptr< pq::connection >
   {
      return borrow( checkout::allow_creation );
   }

   auto connection_pool::connection( const std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< pq::connection >
   {
      check_checkout_deadline( deadline );
      return borrow( checkout::allow_creation, deadline );
   }

   auto connection_pool::try_borrow_idle() -> std::shared_ptr< pq::connection >
   {
      if( m_options.reset == session_reset::discard_all ) {
         throw std::logic_error( "try_borrow_idle() cannot reset a PostgreSQL session" );
      }
      // Avoid copying the polling callback when there is nothing to borrow.
      {
         const std::lock_guard lock( m_mutex );
         if( m_idle.empty() ) {
            m_notify_on_idle = true;
            return {};
         }
      }
      return borrow( checkout::idle_only );
   }

   void connection_pool::return_connection( std::unique_ptr< pq::connection > up ) noexcept
   {
      reservation slot( *this );
      {
         const std::lock_guard lock( m_mutex );
         --m_borrowed;
         slot.reserve( m_processing );
      }
      internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::release, *this, *up );
      prepare_for_idle( *up );
      const bool needs_reset = ( m_options.reset == session_reset::discard_all );
      if( validation_error( *up, needs_reset ).empty() ) {
         // A fresh control block keeps weak pointers from a previous checkout expired.
         // Keep ownership if allocating the list node or control block fails.
         std::unique_ptr< pq::connection, deleter > item( up.release() );
         item.get_deleter().needs_reset = needs_reset;
         try {
            const std::lock_guard lock( m_mutex );
            if( idle_space_unlocked() ) {
               m_idle.emplace_back( std::move( item ) );
               m_notify_on_idle = false;
               slot.release();
               return;
            }
         }
         catch( ... ) {  // NOLINT(bugprone-empty-catch)
            // Return is noexcept. Allocation failure follows the same discard path as a full pool.
         }
         up.reset( item.release() );
      }
      log_discard( *up );
      up.reset();
   }

   auto connection_pool::open_connection( const std::optional< std::chrono::steady_clock::time_point > deadline ) const -> std::shared_ptr< pq::connection >
   {
      // Initialization needs shared ownership. Enable return to the pool only on checkout.
      if( deadline ) {
         check_checkout_deadline( deadline );
         auto attempt = std::visit( []( const auto& info ) { return pq::connection::connect_start( info ); }, m_connection_info );
         return std::shared_ptr< pq::connection >( new pq::connection( pq::connection::private_key(), attempt.finish_native( *deadline ), attempt.m_created_at ), deleter{} );
      }
      return std::visit( []( const auto& info ) {
         return std::shared_ptr< pq::connection >( new pq::connection( pq::connection::private_key(), info ), deleter{} );
      },
                         m_connection_info );
   }

   void connection_pool::initialize_session( const std::shared_ptr< pq::connection >& c ) const
   {
      check_checkout_deadline( c->m_deadline_limit );
      if( m_options.initialize ) {
         m_options.initialize( *c );
         check_checkout_deadline( c->m_deadline_limit );
      }
      if( c.use_count() != 1 ) {
         throw pq::error( "connection has another owner after initialization" );
      }
      if( const auto reason = validation_error( *c ); !reason.empty() ) {
         throw pq::error( std::format( "pool validation failed after initialization: {}", reason ) );
      }
      check_checkout_deadline( c->m_deadline_limit );
   }

   // The reservation counts capacity. The phase owns the resources needed
   // to finish or abandon the checkout, in both blocking and event-loop use.
   class connection_pool::checkout_state
   {
      struct creating
      {
         std::optional< connection_attempt > pending;
      };

      struct resetting
      {
         std::shared_ptr< pq::connection > candidate;
         std::shared_ptr< transaction > query = {};
         bool write = true;
      };

      struct ready
      {
         std::shared_ptr< pq::connection > value;
      };

      using progress = std::variant< std::monostate, creating, resetting, ready >;
      static_assert( std::is_nothrow_move_constructible_v< progress > && std::is_nothrow_move_assignable_v< progress > );

      enum class termination : unsigned char
      {
         failed,
         abandoned
      };

      // Keep the pool alive through cleanup, including return of a ready checkout.
      const std::shared_ptr< connection_pool > m_owner;
      reservation m_slot;
      const std::optional< std::chrono::steady_clock::time_point > m_deadline;
      checkout_settings m_settings;
      // Pool events keep their snapshot even if initialize replaces the connection logger.
      const internal::log_dispatch< log::connection_pool_t > m_logger;
      progress m_progress;

      void attach( std::shared_ptr< pq::connection >& candidate )
      {
         auto& candidate_deleter = deleter::get( candidate );
         const bool created = std::holds_alternative< creating >( m_progress );
         const bool reset = std::holds_alternative< resetting >( m_progress );
         {
            const std::lock_guard lock( m_owner->m_mutex );
            candidate_deleter.m_pool = m_owner;
            m_slot.release();
            ++m_owner->m_borrowed;
         }
         // Move the candidate out before replacing its phase. From here on,
         // even a failed handoff returns it through the ordinary deleter.
         m_progress = ready{ std::move( candidate ) };
         const auto& c = std::get< ready >( m_progress ).value;
         m_owner->notify_change();
         if( created ) {
            m_logger.result( &log::connection_pool_t::create, *m_owner, *c );
            reset_handlers_and_diagnostics( *c );
         }
         else if( reset ) {
            m_logger.result( &log::connection_pool_t::reset, *m_owner, *c );
            reset_handlers_and_diagnostics( *c );
         }
         else {
            configure( *c, std::move( m_settings ) );
         }
         c->m_deadline_limit.reset();
         c->m_deadline = m_deadline;
         m_logger.invoke( &log::connection_pool_t::borrow, *m_owner, *c );
      }

      void acquire( const checkout mode )
      {
         change_notification notification{ *m_owner };
         for( ;; ) {
            std::shared_ptr< pq::connection > c;
            {
               const std::lock_guard lock( m_owner->m_mutex );
               check_checkout_deadline( m_deadline );
               if( m_owner->m_idle.empty() ) {
                  if( mode == checkout::idle_only ) {
                     m_owner->m_notify_on_idle = true;
                     return;
                  }
                  if( !m_owner->capacity_available_unlocked() ) {
                     m_owner->m_notify_on_idle = true;
                     throw pq::pool_exhausted( "connection pool exhausted" );
                  }
                  m_slot.reserve( m_owner->m_creating );
               }
               else {
                  c = std::move( m_owner->m_idle.back() );
                  m_owner->m_idle.pop_back();
                  m_slot.reserve( m_owner->m_processing );
               }
            }
            if( !c ) {
               notification.changed = false;
               m_progress = creating{};
               m_logger.before( &log::connection_pool_t::create, *m_owner );
               return;
            }
            const bool needs_reset = deleter::get( c ).needs_reset;
            if( m_owner->validation_error( *c, needs_reset ).empty() ) {
               notification.changed = false;
               if( needs_reset ) {
                  begin_reset( std::move( c ) );
               }
               else {
                  attach( c );
               }
               return;
            }
            m_owner->log_discard( *c );
            c.reset();
            m_slot.cancel();
            notification.changed = true;
         }
      }

      void begin_reset( std::shared_ptr< pq::connection > candidate )
      {
         m_progress = resetting{ std::move( candidate ) };
         const auto& c = std::get< resetting >( m_progress ).candidate;
         m_logger.before( &log::connection_pool_t::reset, *m_owner, *c );
         check_checkout_deadline( m_deadline );
         c->m_deadline_limit = m_deadline;
         configure( *c, std::move( m_settings ) );
      }

      void finish_reset( resetting& reset, const result& response )
      {
         // The direct() handle used for nonblocking DISCARD ALL would count as another owner below.
         reset.query.reset();
         if( ( response.status() != result_status::command_ok ) || ( response.command_tag() != "DISCARD ALL" ) ) {
            throw result_error( "unexpected DISCARD ALL response" );
         }
         if( reset.candidate.use_count() != 1 ) {
            throw pq::error( "connection has another owner after DISCARD ALL" );
         }
         if( const auto reason = reuse_error( *reset.candidate ); !reason.empty() ) {
            throw pq::error( std::format( "pool validation failed after DISCARD ALL: {}", reason ) );
         }
         m_owner->initialize_session( reset.candidate );
         attach( reset.candidate );
      }

      void finish_creation( std::shared_ptr< pq::connection > c )
      {
         c->m_deadline_limit = m_deadline;
         try {
            configure( *c, std::move( m_settings ) );
            m_owner->initialize_session( c );
         }
         catch( ... ) {
            m_owner->log_discard( *c );
            throw;
         }
         attach( c );
      }

      void cancel( const termination reason ) noexcept
      {
         using events = log::connection_pool_t;
         events::create_t events::* event;
         if( auto* reset = std::get_if< resetting >( &m_progress ) ) {
            reset->query.reset();
            m_owner->log_discard( *reset->candidate );
            reset->candidate->invalidate();
            event = ( reason == termination::failed ) ? &events::reset_failed : &events::reset_abandoned;
         }
         else if( std::holds_alternative< creating >( m_progress ) ) {
            event = ( reason == termination::failed ) ? &events::create_failed : &events::create_abandoned;
         }
         else {
            return;
         }
         // Close detached resources before advertising capacity to callbacks.
         m_progress = std::monostate{};
         m_slot.cancel();
         m_owner->notify_change();
         m_logger.invoke( event, *m_owner );
      }

      auto take_ready() -> std::shared_ptr< pq::connection >
      {
         auto c = std::move( std::get< ready >( m_progress ).value );
         m_progress = std::monostate{};
         return c;
      }

   public:
      explicit checkout_state( std::shared_ptr< connection_pool > pool, const std::optional< std::chrono::steady_clock::time_point > deadline = std::nullopt )
         : m_owner( std::move( pool ) ),
           m_slot( *m_owner ),
           m_deadline( deadline ),
           m_settings{ m_owner->m_timeout, m_owner->m_poll, m_owner->log_handler() },
           m_logger( m_settings.logger, &log::connection_pool )
      {}

      checkout_state( const checkout_state& ) = delete;
      checkout_state( checkout_state&& ) = delete;
      void operator=( const checkout_state& ) = delete;
      void operator=( checkout_state&& ) = delete;

      ~checkout_state()
      {
         cancel( termination::abandoned );
      }

      void fail() noexcept
      {
         cancel( termination::failed );
      }

      auto finish( const checkout mode ) -> std::shared_ptr< pq::connection >
      {
         acquire( mode );
         if( auto* reset = std::get_if< resetting >( &m_progress ) ) {
            const auto response = reset->candidate->execute( "DISCARD ALL" );
            finish_reset( *reset, response );
         }
         else if( std::holds_alternative< creating >( m_progress ) ) {
            finish_creation( m_owner->open_connection( m_deadline ) );
         }
         else if( std::holds_alternative< std::monostate >( m_progress ) ) {
            return {};
         }
         // Attachment callbacks can consume the remaining budget. A ready
         // checkout returns through the ordinary deleter on expiry.
         check_checkout_deadline( m_deadline );
         return take_ready();
      }

      void start()
      {
         acquire( checkout::allow_creation );
         if( auto* reset = std::get_if< resetting >( &m_progress ) ) {
            reset->query = reset->candidate->direct();
            reset->query->send( "DISCARD ALL" );
         }
         else if( auto* create = std::get_if< creating >( &m_progress ) ) {
            create->pending.emplace( std::visit( []( const auto& info ) { return pq::connection::connect_start( info ); }, m_owner->m_connection_info ) );
         }
         else {
            return;
         }
         m_owner->notify_change();
      }

      [[nodiscard]] auto interest() const -> socket_interest
      {
         if( const auto* reset = std::get_if< resetting >( &m_progress ) ) {
            return { reset->candidate->socket(), true, reset->write };
         }
         if( const auto* create = std::get_if< creating >( &m_progress ) ) {
            assert( create->pending );
            return create->pending->interest();
         }
         throw std::logic_error( "pool checkout has no pending connection" );
      }

      auto poll() -> std::shared_ptr< pq::connection >
      {
         if( auto* reset = std::get_if< resetting >( &m_progress ) ) {
            if( reset->write ) {
               reset->write = !reset->candidate->try_flush();
            }
            reset->candidate->consume_input();
            const auto response = reset->query->try_get_result();
            if( !response ) {
               return {};
            }
            finish_reset( *reset, *response );
         }
         else if( auto* create = std::get_if< creating >( &m_progress ) ) {
            assert( create->pending );
            auto& attempt = *create->pending;
            auto pgconn = attempt.poll_native();
            if( !pgconn ) {
               return {};
            }
            auto c = std::shared_ptr< pq::connection >( new pq::connection( pq::connection::private_key(), std::move( pgconn ), attempt.m_created_at ), deleter{} );
            create->pending.reset();
            finish_creation( std::move( c ) );
         }
         return take_ready();
      }
   };

   auto connection_pool::borrow( const checkout mode, const std::optional< std::chrono::steady_clock::time_point > deadline ) -> std::shared_ptr< pq::connection >
   {
      checkout_state request( shared_from_this(), deadline );
      try {
         return request.finish( mode );
      }
      catch( ... ) {
         request.fail();
         throw;
      }
   }

   struct connection_pool_attempt::state
   {
      connection_pool::checkout_state request;

      explicit state( std::shared_ptr< connection_pool > pool )
         : request( std::move( pool ) )
      {}
   };

   auto connection_pool::connection_start() -> connection_pool_attempt
   {
      auto s = std::make_unique< connection_pool_attempt::state >( shared_from_this() );
      try {
         s->request.start();
      }
      catch( ... ) {
         s->request.fail();
         throw;
      }
      return connection_pool_attempt( std::move( s ) );
   }

   connection_pool_attempt::connection_pool_attempt( std::unique_ptr< state > s ) noexcept
      : m_state( std::move( s ) )
   {}

   connection_pool_attempt::connection_pool_attempt( connection_pool_attempt&& ) noexcept = default;
   auto connection_pool_attempt::operator=( connection_pool_attempt&& ) noexcept -> connection_pool_attempt& = default;
   connection_pool_attempt::~connection_pool_attempt() = default;

   auto connection_pool_attempt::interest() const -> socket_interest
   {
      if( !m_state ) {
         throw std::logic_error( "inactive connection pool attempt" );
      }
      return m_state->request.interest();
   }

   auto connection_pool_attempt::poll() -> std::shared_ptr< connection >
   {
      // Leave the handle empty during callbacks so recursive poll() and interest() fail.
      auto s = std::move( m_state );
      if( !s ) {
         throw std::logic_error( "inactive connection pool attempt" );
      }
      try {
         auto c = s->request.poll();
         if( !c ) {
            m_state = std::move( s );
         }
         return c;
      }
      catch( ... ) {
         s->request.fail();
         throw;
      }
   }

   auto connection_pool::add_connection() -> bool
   {
      const auto keep_alive = shared_from_this();
      const auto snapshot = log_handler();
      const internal::log_dispatch logger( snapshot, &log::connection_pool );
      try {
         change_notification notification{ *this };
         reservation creation( *this );
         reservation idle( *this );
         {
            const std::lock_guard lock( m_mutex );
            if( !idle_space_unlocked() || !capacity_available_unlocked() ) {
               return false;
            }
            creation.reserve( m_creating );
            idle.reserve( m_adding );
         }

         notification.changed = true;
         logger.before( &log::connection_pool_t::create, *this );
         // Allocate the node before reporting success. Publish only after all
         // callbacks finish, so a borrower cannot race with the creation logger.
         std::list< std::shared_ptr< pq::connection > > pending( 1 );
         pending.front() = open_connection();
         try {
            configure( *pending.front(), { m_timeout, m_poll, snapshot } );
            initialize_session( pending.front() );
         }
         catch( ... ) {
            log_discard( *pending.front() );
            throw;
         }
         logger.result( &log::connection_pool_t::create, *this, *pending.front() );
         prepare_for_idle( *pending.front() );
         const std::lock_guard lock( m_mutex );
         m_idle.splice( m_idle.end(), pending );
         m_notify_on_idle = false;
         idle.release();
         creation.release();
         return true;
      }
      catch( ... ) {
         logger.invoke( &log::connection_pool_t::create_failed, *this );
         throw;
      }
   }

   auto connection_pool::statistics() const noexcept -> connection_pool_statistics
   {
      const std::lock_guard lock( m_mutex );
      return statistics_unlocked();
   }

   auto connection_pool::snapshot() const -> connection_pool_snapshot
   {
      connection_pool_snapshot result;
      const std::lock_guard lock( m_mutex );
      result.statistics = statistics_unlocked();
      result.idle_created_at.reserve( result.statistics.idle );
      for( const auto& item : m_idle ) {
         result.idle_created_at.push_back( item->created_at() );
      }
      return result;
   }

   auto connection_pool::empty() const noexcept -> bool
   {
      const std::lock_guard lock( m_mutex );
      return m_idle.empty();
   }

   auto connection_pool::size() const noexcept -> std::size_t
   {
      const std::lock_guard lock( m_mutex );
      return m_idle.size();
   }

   auto connection_pool::borrowed() const noexcept -> std::size_t
   {
      const std::lock_guard lock( m_mutex );
      return m_borrowed;
   }

   void connection_pool::erase_invalid()
   {
      const auto keep_alive = shared_from_this();
      change_notification notification{ *this };
      // Rotate one entry at a time so other idle connections remain available.
      // Bound the pass even when more connections are returned concurrently.
      std::list< std::shared_ptr< pq::connection > > item;
      for( auto remaining = size(); remaining != 0; --remaining ) {
         reservation slot( *this );
         {
            const std::lock_guard lock( m_mutex );
            if( m_idle.empty() ) {
               break;
            }
            item.splice( item.end(), m_idle, m_idle.begin() );
            slot.reserve( m_processing );
         }
         if( validation_error( *item.front(), deleter::get( item.front() ).needs_reset ).empty() ) {
            const std::lock_guard lock( m_mutex );
            // Another return can fill the idle slot during validation.
            if( idle_space_unlocked() ) {
               m_idle.splice( m_idle.end(), item );
               // Wake a missed checkout without making cleanup wake itself on every pass.
               if( std::exchange( m_notify_on_idle, false ) ) {
                  notification.changed = true;
               }
               slot.release();
               continue;
            }
         }
         log_discard( *item.front() );
         item.clear();
         notification.changed = true;
      }
   }

}  // namespace tao::pq
