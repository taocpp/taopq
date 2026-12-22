// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_POOL_HPP
#define TAO_PQ_INTERNAL_POOL_HPP

#include <chrono>
#include <cstddef>
#include <exception>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include <tao/pq/exception.hpp>

namespace tao::pq::internal
{
   struct pool_statistics
   {
      std::size_t idle = 0;
      std::size_t borrowed = 0;
      std::size_t creating = 0;
      std::size_t processing = 0;

      [[nodiscard]] auto total() const noexcept -> std::size_t
      {
         return idle + borrowed + creating + processing;
      }
   };

   struct pool_snapshot
   {
      pool_statistics statistics;
      std::vector< std::chrono::steady_clock::time_point > idle_created_at;
   };

   template< typename T >
   class pool
      : public std::enable_shared_from_this< pool< T > >
   {
   private:
      const std::size_t m_max_connections;
      const std::size_t m_max_idle_connections;
      std::list< std::shared_ptr< T > > m_items;
      mutable std::mutex m_mutex;
      std::size_t m_borrowed = 0;
      std::size_t m_creating = 0;
      std::size_t m_adding = 0;  // Subset of m_creating reserved for the idle list.
      std::size_t m_processing = 0;

      struct deleter final
      {
         std::weak_ptr< pool > m_pool;

         void operator()( T* item ) const noexcept
         {
            std::unique_ptr< T > up( item );
            if( const auto p = m_pool.lock() ) {
               p->push( std::move( up ) );
               p->v_on_change();
            }
         }
      };

   protected:
      explicit pool( const std::optional< std::size_t > max_connections = std::nullopt, const std::optional< std::size_t > max_idle_connections = std::nullopt )
         : m_max_connections( max_connections.value_or( std::numeric_limits< std::size_t >::max() ) ),
           m_max_idle_connections( max_idle_connections.value_or( m_max_connections ) )
      {
         if( m_max_connections == 0 ) {
            throw std::invalid_argument( "max_connections must be positive" );
         }
         if( m_max_idle_connections > m_max_connections ) {
            throw std::invalid_argument( "max_idle_connections exceeds max_connections" );
         }
      }

      virtual ~pool() = default;

      // create a new T
      [[nodiscard]] virtual auto v_create() const -> std::unique_ptr< T > = 0;
      [[nodiscard]] virtual auto v_is_valid( T& ) const noexcept -> bool = 0;
      virtual void v_on_return( T& ) const noexcept {}
      virtual void v_on_discard( T& ) const noexcept {}
      virtual void v_on_change() const noexcept {}

   private:
      [[nodiscard]] auto statistics_unlocked() const noexcept -> pool_statistics
      {
         return { m_items.size(), m_borrowed, m_creating, m_processing };
      }

      [[nodiscard]] auto idle_space_unlocked() const noexcept -> bool
      {
         return m_items.size() + m_adding < m_max_idle_connections;
      }

      void check_capacity_unlocked() const
      {
         if( statistics_unlocked().total() >= m_max_connections ) {
            throw pq::pool_exhausted( "connection pool exhausted" );
         }
      }

      // Declare before reservations so callbacks see the completed operation,
      // including released capacity when creation throws.
      struct change_notification
      {
         const pool& owner;
         bool changed = false;

         ~change_notification()
         {
            if( changed ) {
               owner.v_on_change();
            }
         }
      };

      // A reservation counts an entry while it is outside the idle list and
      // not yet borrowed. Reserve and commit under the pool lock. Failure
      // releases the slot automatically after the candidate has been destroyed.
      class reservation
      {
         pool& m_owner;
         std::size_t* m_count = nullptr;

      public:
         explicit reservation( pool& owner ) noexcept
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

      void push( std::unique_ptr< T > up ) noexcept
      {
         reservation slot( *this );
         {
            const std::lock_guard lock( m_mutex );
            --m_borrowed;
            slot.reserve( m_processing );
         }
         this->v_on_return( *up );
         if( this->v_is_valid( *up ) ) {
            // Keep ownership if allocating the list node or control block fails.
            std::unique_ptr< T, deleter > item( up.release() );
            try {
               const std::lock_guard lock( m_mutex );
               if( idle_space_unlocked() ) {
                  m_items.emplace_back( std::move( item ) );
                  slot.release();
                  return;
               }
            }
            catch( ... ) {
               // Allocation failure also discards the connection.
            }
            up.reset( item.release() );
         }
         this->v_on_discard( *up );
         up.reset();
      }

      template< typename Initialize >
      [[nodiscard]] auto create_candidate( Initialize& initialize ) -> std::shared_ptr< T >
      {
         // The candidate stays detached until initialization and validation succeed.
         const std::shared_ptr< T > item{ v_create().release(), deleter() };
         try {
            initialize( *item );
         }
         catch( ... ) {
            this->v_on_discard( *item );
            throw;
         }
         if( item.use_count() != 1 || !this->v_is_valid( *item ) ) {
            this->v_on_discard( *item );
            throw pq::error( "new connection failed pool validation" );
         }
         return item;
      }

   public:
      pool( const pool& ) = delete;
      pool( pool&& ) = delete;
      void operator=( const pool& ) = delete;
      void operator=( pool&& ) = delete;

      static void attach( const std::shared_ptr< T >& sp, std::weak_ptr< pool >&& p )
      {
         const auto d = std::get_deleter< deleter >( sp );
         if( !d ) {
            std::terminate();
         }
         const auto old_pool = d->m_pool.lock();
         const auto new_pool = p.lock();
         if( old_pool == new_pool ) {
            return;
         }
         if( old_pool && new_pool ) {
            const std::scoped_lock lock( old_pool->m_mutex, new_pool->m_mutex );
            new_pool->check_capacity_unlocked();
            --old_pool->m_borrowed;
            ++new_pool->m_borrowed;
         }
         else if( old_pool ) {
            const std::lock_guard lock( old_pool->m_mutex );
            --old_pool->m_borrowed;
         }
         else if( new_pool ) {
            const std::lock_guard lock( new_pool->m_mutex );
            new_pool->check_capacity_unlocked();
            ++new_pool->m_borrowed;
         }
         d->m_pool = std::move( p );
         if( old_pool ) {
            old_pool->v_on_change();
         }
         if( new_pool ) {
            new_pool->v_on_change();
         }
      }

      static void detach( const std::shared_ptr< T >& sp ) noexcept
      {
         attach( sp, {} );
      }

   protected:
      enum class checkout
      {
         idle_only,
         allow_creation
      };

      template< typename Before, typename Initialize >
      [[nodiscard]] auto acquire( const checkout mode, Before before, Initialize initialize ) -> std::shared_ptr< T >
      {
         change_notification notification{ *this };
         for( ;; ) {
            reservation slot( *this );
            std::shared_ptr< T > item;
            {
               const std::lock_guard lock( m_mutex );
               if( m_items.empty() ) {
                  if( mode == checkout::idle_only ) {
                     return {};
                  }
                  check_capacity_unlocked();
                  slot.reserve( m_creating );
               }
               else {
                  item = std::move( m_items.back() );
                  m_items.pop_back();
                  slot.reserve( m_processing );
               }
            }

            notification.changed = true;
            if( !item ) {
               before();
               item = create_candidate( initialize );
            }
            else if( !this->v_is_valid( *item ) ) {
               this->v_on_discard( *item );
               continue;
            }

            const std::lock_guard lock( m_mutex );
            std::get_deleter< deleter >( item )->m_pool = this->weak_from_this();
            slot.release();
            ++m_borrowed;
            return item;
         }
      }

      template< typename Before, typename Initialize, typename Ready >
      [[nodiscard]] auto add_idle( Before before, Initialize initialize, Ready ready ) -> bool
      {
         change_notification notification{ *this };
         reservation creation( *this );
         reservation idle( *this );
         {
            const std::lock_guard lock( m_mutex );
            if( !idle_space_unlocked() || statistics_unlocked().total() >= m_max_connections ) {
               return false;
            }
            creation.reserve( m_creating );
            idle.reserve( m_adding );
         }

         notification.changed = true;
         before();
         // Allocate the node before reporting success. Publish only after all
         // callbacks finish, so a borrower cannot race with the creation logger.
         std::list< std::shared_ptr< T > > pending( 1 );
         pending.front() = create_candidate( initialize );
         ready( *pending.front() );
         const std::lock_guard lock( m_mutex );
         m_items.splice( m_items.end(), pending );
         idle.release();
         creation.release();
         return true;
      }

   public:
      [[nodiscard]] auto get() -> std::shared_ptr< T >
      {
         return acquire( checkout::allow_creation, [] {}, []( T& ) {} );
      }

      [[nodiscard]] auto statistics() const noexcept -> pool_statistics
      {
         const std::lock_guard lock( m_mutex );
         return statistics_unlocked();
      }

      [[nodiscard]] auto snapshot() const -> pool_snapshot
      {
         pool_snapshot result;
         const std::lock_guard lock( m_mutex );
         result.statistics = statistics_unlocked();
         result.idle_created_at.reserve( result.statistics.idle );
         for( const auto& item : m_items ) {
            result.idle_created_at.push_back( item->created_at() );
         }
         return result;
      }

      [[nodiscard]] auto empty() const noexcept -> bool
      {
         const std::lock_guard lock( m_mutex );
         return m_items.empty();
      }

      [[nodiscard]] auto size() const noexcept -> std::size_t
      {
         const std::lock_guard lock( m_mutex );
         return m_items.size();
      }

      [[nodiscard]] auto attached() const noexcept -> std::size_t
      {
         const std::lock_guard lock( m_mutex );
         return m_borrowed;
      }

      void erase_invalid()
      {
         change_notification notification{ *this };
         // Rotate one entry at a time so other idle connections remain available.
         // Bound the pass even when more connections are returned concurrently.
         std::list< std::shared_ptr< T > > item;
         for( auto remaining = size(); remaining != 0; --remaining ) {
            reservation slot( *this );
            {
               const std::lock_guard lock( m_mutex );
               if( m_items.empty() ) {
                  break;
               }
               item.splice( item.end(), m_items, m_items.begin() );
               slot.reserve( m_processing );
            }
            if( this->v_is_valid( *item.front() ) ) {
               const std::lock_guard lock( m_mutex );
               // Another return can fill the idle slot during validation.
               if( idle_space_unlocked() ) {
                  m_items.splice( m_items.end(), item );
                  slot.release();
                  continue;
               }
            }
            this->v_on_discard( *item.front() );
            item.clear();
            notification.changed = true;
         }
      }
   };

}  // namespace tao::pq::internal

#endif
