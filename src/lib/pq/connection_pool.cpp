// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection_pool.hpp>

#include <functional>
#include <initializer_list>
#include <list>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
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
   struct connection_pool::deleter final
   {
      std::weak_ptr< connection_pool > m_pool;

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
      void operator=( const reservation& ) = delete;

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
      if( m_options.max_connections == 0 ) {
         throw std::invalid_argument( "max_connections must be positive" );
      }
      if( m_options.max_connections && m_options.max_idle_connections > m_options.max_connections ) {
         throw std::invalid_argument( "max_idle_connections exceeds max_connections" );
      }
   }

   auto connection_pool::create( const std::string_view connection_info, connection_pool_options options ) -> std::shared_ptr< connection_pool >
   {
      pq::connection::validate_connection_info( connection_info );
      return std::make_shared< connection_pool >( private_key(), std::string( connection_info ), std::move( options ) );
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
      return !m_options.max_idle_connections || m_idle.size() + m_adding < *m_options.max_idle_connections;
   }

   auto connection_pool::capacity_available_unlocked() const noexcept -> bool
   {
      return !m_options.max_connections || statistics_unlocked().total() < *m_options.max_connections;
   }

   auto connection_pool::is_valid( const pq::connection& c ) const noexcept -> bool
   {
      if( c.m_discard_on_return || c.m_streaming_mode || c.m_pipeline_needs_sync || !c.is_idle() || c.pipeline_status() != pipeline_status::off ) {
         return false;
      }
      const auto* encoding = PQparameterStatus( c.underlying_raw_ptr(), "client_encoding" );
      if( !encoding || std::string_view( encoding ) != "UTF8" ) {
         return false;
      }
      try {
         return !m_options.validate || m_options.validate( c );
      }
      catch( ... ) {
         internal::log_dispatch( log_handler(), &log::connection_pool ).invoke( &log::connection_pool_t::validation_failed, *this, c );
         return false;
      }
   }

   void connection_pool::reset_checkout_state( pq::connection& c ) noexcept
   {
      c.reset_notice_handler();
      c.m_notice_exception = nullptr;
      c.reset_notification_handler();
      c.m_notification_handlers.clear();
      c.m_notification_exception = nullptr;
      c.reset_log_handler();
      // The last checkout owner has released the connection, so no poll is active.
      c.m_poll = internal::poll;
      c.reset_error_verbosity();
      c.reset_error_context_visibility();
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

   void connection_pool::configure( pq::connection& c, const std::optional< std::chrono::milliseconds > timeout, std::function< poll::callback > poll, const std::shared_ptr< const pq::log >& snapshot )
   {
      c.m_timeout = timeout;
      c.set_poll_callback( std::move( poll ) );
      c.set_log_handler( snapshot );
   }

   auto connection_pool::connection() -> std::shared_ptr< pq::connection >
   {
      return borrow( checkout::allow_creation );
   }

   auto connection_pool::try_borrow() -> std::shared_ptr< pq::connection >
   {
      // Avoid copying the polling callback when there is nothing to borrow.
      if( empty() ) {
         return {};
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
      reset_checkout_state( *up );
      if( is_valid( *up ) ) {
         // A fresh control block keeps weak pointers from a previous checkout expired.
         // Keep ownership if allocating the list node or control block fails.
         std::unique_ptr< pq::connection, deleter > item( up.release() );
         try {
            const std::lock_guard lock( m_mutex );
            if( idle_space_unlocked() ) {
               m_idle.emplace_back( std::move( item ) );
               slot.release();
               return;
            }
         }
         catch( ... ) {
            // Allocation failure also discards the connection.
         }
         up.reset( item.release() );
      }
      log_discard( *up );
      up.reset();
   }

   auto connection_pool::open_connection() const -> std::shared_ptr< pq::connection >
   {
      // Initialization needs shared ownership. Enable return to the pool only on checkout.
      return std::visit( []( const auto& info ) {
         return std::shared_ptr< pq::connection >( new pq::connection( pq::connection::private_key(), info ), deleter{} );
      },
                         m_connection_info );
   }

   void connection_pool::initialize_connection( const std::shared_ptr< pq::connection >& c, const std::optional< std::chrono::milliseconds > timeout, const std::function< poll::callback >& poll, const std::shared_ptr< const pq::log >& snapshot ) const
   {
      try {
         configure( *c, timeout, poll, snapshot );
         if( m_options.initialize ) {
            m_options.initialize( *c );
         }
      }
      catch( ... ) {
         log_discard( *c );
         throw;
      }
      if( c.use_count() != 1 || !is_valid( *c ) ) {
         log_discard( *c );
         throw pq::error( "new connection failed pool validation" );
      }
   }

   // Synchronous and event-loop checkouts share the same reservation and
   // configuration snapshot. Keep the pool alive across all user callbacks.
   class connection_pool::checkout_state
   {
      const std::shared_ptr< connection_pool > m_owner;
      reservation m_slot;
      const std::optional< std::chrono::milliseconds > m_timeout;
      std::function< poll::callback > m_poll;
      const std::shared_ptr< const pq::log > m_snapshot;

      void attach( const std::shared_ptr< pq::connection >& c, const bool created )
      {
         {
            const std::lock_guard lock( m_owner->m_mutex );
            std::get_deleter< deleter >( c )->m_pool = m_owner;
            m_slot.release();
            ++m_owner->m_borrowed;
         }
         m_owner->notify_change();
         const internal::log_dispatch logger( m_snapshot, &log::connection_pool );
         if( created ) {
            logger.result( &log::connection_pool_t::create, *m_owner, *c );
            reset_checkout_state( *c );
         }
         configure( *c, m_timeout, std::move( m_poll ), m_snapshot );
         logger.invoke( &log::connection_pool_t::borrow, *m_owner, *c );
      }

   public:
      explicit checkout_state( std::shared_ptr< connection_pool > pool )
         : m_owner( std::move( pool ) ),
           m_slot( *m_owner ),
           m_timeout( m_owner->m_timeout ),
           m_poll( m_owner->m_poll ),
           m_snapshot( m_owner->log_handler() )
      {}

      // An empty result reserves creation unless the caller asked for idle only.
      auto acquire( const checkout mode ) -> std::shared_ptr< pq::connection >
      {
         change_notification notification{ *m_owner };
         for( ;; ) {
            std::shared_ptr< pq::connection > c;
            {
               const std::lock_guard lock( m_owner->m_mutex );
               if( m_owner->m_idle.empty() ) {
                  if( mode == checkout::idle_only ) {
                     return {};
                  }
                  if( !m_owner->capacity_available_unlocked() ) {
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
               internal::log_dispatch( m_snapshot, &log::connection_pool ).before( &log::connection_pool_t::create, *m_owner );
               return {};
            }
            if( m_owner->is_valid( *c ) ) {
               notification.changed = false;
               attach( c, false );
               return c;
            }
            m_owner->log_discard( *c );
            c.reset();
            m_slot.cancel();
            notification.changed = true;
         }
      }

      auto complete( std::shared_ptr< pq::connection > c ) -> std::shared_ptr< pq::connection >
      {
         m_owner->initialize_connection( c, m_timeout, m_poll, m_snapshot );
         attach( c, true );
         return c;
      }

      void cancel( log::connection_pool_t::create_t log::connection_pool_t::* event ) noexcept
      {
         m_slot.cancel();
         m_owner->notify_change();
         internal::log_dispatch( m_snapshot, &log::connection_pool ).invoke( event, *m_owner );
      }

      static auto poll_connection( connection_attempt& attempt ) -> std::shared_ptr< pq::connection >
      {
         if( auto pgconn = attempt.poll_native() ) {
            return std::shared_ptr< pq::connection >( new pq::connection( pq::connection::private_key(), std::move( pgconn ), attempt.m_created_at ), deleter{} );
         }
         return {};
      }
   };

   auto connection_pool::borrow( const checkout mode ) -> std::shared_ptr< pq::connection >
   {
      checkout_state request( shared_from_this() );
      if( auto c = request.acquire( mode ); c || mode == checkout::idle_only ) {
         return c;
      }
      try {
         return request.complete( open_connection() );
      }
      catch( ... ) {
         request.cancel( &log::connection_pool_t::create_failed );
         throw;
      }
   }

   struct connection_pool_attempt::state
   {
      connection_pool::checkout_state request;
      std::shared_ptr< connection > ready;
      std::optional< connection_attempt > pending;
      bool first = true;

      explicit state( std::shared_ptr< connection_pool > pool )
         : request( std::move( pool ) )
      {}

      state( const state& ) = delete;
      state( state&& ) = delete;
      void operator=( const state& ) = delete;
      void operator=( state&& ) = delete;

      ~state()
      {
         if( pending ) {
            pending.reset();
            request.cancel( &log::connection_pool_t::create_abandoned );
         }
      }
   };

   auto connection_pool::connection_start() -> connection_pool_attempt
   {
      auto s = std::make_unique< connection_pool_attempt::state >( shared_from_this() );
      s->ready = s->request.acquire( checkout::allow_creation );
      if( !s->ready ) {
         try {
            s->pending.emplace( std::visit( []( const auto& info ) { return pq::connection::connect_start( info ); }, m_connection_info ) );
         }
         catch( ... ) {
            s->request.cancel( &log::connection_pool_t::create_failed );
            throw;
         }
         notify_change();
      }
      return connection_pool_attempt( std::move( s ) );
   }

   connection_pool_attempt::connection_pool_attempt( std::unique_ptr< state > s ) noexcept
      : m_state( std::move( s ) )
   {}

   connection_pool_attempt::connection_pool_attempt( connection_pool_attempt&& ) noexcept = default;
   auto connection_pool_attempt::operator=( connection_pool_attempt&& ) noexcept -> connection_pool_attempt& = default;
   connection_pool_attempt::~connection_pool_attempt() = default;

   auto connection_pool_attempt::socket() const -> int
   {
      if( !m_state || !m_state->pending ) {
         throw std::logic_error( "pool checkout has no pending connection" );
      }
      return m_state->pending->socket();
   }

   auto connection_pool_attempt::wait_for_write() const -> bool
   {
      if( !m_state || !m_state->pending ) {
         throw std::logic_error( "pool checkout has no pending connection" );
      }
      return m_state->pending->wait_for_write();
   }

   auto connection_pool_attempt::poll() -> std::shared_ptr< connection >
   {
      if( !m_state ) {
         throw std::logic_error( "inactive connection pool attempt" );
      }
      // Consume before callbacks can re-enter poll() or destroy the attempt.
      auto s = std::move( m_state );
      if( !s->pending ) {
         return std::move( s->ready );
      }
      try {
         // libpq requires a writable socket before the first PQconnectPoll.
         if( !std::exchange( s->first, false ) ) {
            if( auto c = connection_pool::checkout_state::poll_connection( *s->pending ) ) {
               s->pending.reset();
               return s->request.complete( std::move( c ) );
            }
         }
         m_state = std::move( s );
         return {};
      }
      catch( ... ) {
         s->pending.reset();
         s->request.cancel( &log::connection_pool_t::create_failed );
         throw;
      }
   }

   auto connection_pool::add_connection() -> bool
   {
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
         initialize_connection( pending.front(), m_timeout, m_poll, snapshot );
         logger.result( &log::connection_pool_t::create, *this, *pending.front() );
         reset_checkout_state( *pending.front() );
         const std::lock_guard lock( m_mutex );
         m_idle.splice( m_idle.end(), pending );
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

   auto connection_pool::attached() const noexcept -> std::size_t
   {
      const std::lock_guard lock( m_mutex );
      return m_borrowed;
   }

   void connection_pool::erase_invalid()
   {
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
         if( is_valid( *item.front() ) ) {
            const std::lock_guard lock( m_mutex );
            // Another return can fill the idle slot during validation.
            if( idle_space_unlocked() ) {
               m_idle.splice( m_idle.end(), item );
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
