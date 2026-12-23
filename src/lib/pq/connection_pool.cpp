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

   void connection_pool::configure( pq::connection& c, std::function< poll::callback > poll, const std::shared_ptr< const pq::log >& snapshot ) const
   {
      c.m_timeout = m_timeout;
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

   auto connection_pool::create_connection( const std::shared_ptr< const pq::log >& snapshot ) const -> std::shared_ptr< pq::connection >
   {
      // Initialization needs shared ownership. Enable return to the pool only on checkout.
      const auto c = std::visit( []( const auto& info ) {
         return std::shared_ptr< pq::connection >( new pq::connection( pq::connection::private_key(), info ), deleter{} );
      },
                                 m_connection_info );
      try {
         configure( *c, m_poll, snapshot );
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
      return c;
   }

   auto connection_pool::borrow( const checkout mode ) -> std::shared_ptr< pq::connection >
   {
      auto poll = m_poll;
      const auto snapshot = log_handler();
      const internal::log_dispatch logger( snapshot, &log::connection_pool );
      std::shared_ptr< pq::connection > result;
      bool creating = false;
      try {
         change_notification notification{ *this };
         for( ;; ) {
            reservation slot( *this );
            {
               const std::lock_guard lock( m_mutex );
               if( m_idle.empty() ) {
                  if( mode == checkout::idle_only ) {
                     return {};
                  }
                  if( !capacity_available_unlocked() ) {
                     throw pq::pool_exhausted( "connection pool exhausted" );
                  }
                  slot.reserve( m_creating );
                  creating = true;
               }
               else {
                  result = std::move( m_idle.back() );
                  m_idle.pop_back();
                  slot.reserve( m_processing );
               }
            }

            notification.changed = true;
            if( creating ) {
               logger.before( &log::connection_pool_t::create, *this );
               result = create_connection( snapshot );
            }
            else if( !is_valid( *result ) ) {
               log_discard( *result );
               result.reset();
               continue;
            }

            const std::lock_guard lock( m_mutex );
            std::get_deleter< deleter >( result )->m_pool = weak_from_this();
            slot.release();
            ++m_borrowed;
            break;
         }
      }
      catch( ... ) {
         if( creating ) {
            logger.invoke( &log::connection_pool_t::create_failed, *this );
         }
         throw;
      }
      if( creating ) {
         logger.result( &log::connection_pool_t::create, *this, *result );
         reset_checkout_state( *result );
      }
      configure( *result, std::move( poll ), snapshot );
      logger.invoke( &log::connection_pool_t::borrow, *this, *result );
      return result;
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
         pending.front() = create_connection( snapshot );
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
