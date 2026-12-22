// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_POOL_HPP
#define TAO_PQ_INTERNAL_POOL_HPP

#include <cstddef>
#include <exception>
#include <list>
#include <memory>
#include <mutex>
#include <utility>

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

   template< typename T >
   class pool
      : public std::enable_shared_from_this< pool< T > >
   {
   private:
      std::list< std::shared_ptr< T > > m_items;
      mutable std::mutex m_mutex;
      std::size_t m_borrowed = 0;
      std::size_t m_creating = 0;
      std::size_t m_processing = 0;

      struct deleter final
      {
         std::weak_ptr< pool > m_pool;

         void operator()( T* item ) const noexcept
         {
            std::unique_ptr< T > up( item );
            if( const auto p = m_pool.lock() ) {
               p->push( std::move( up ) );
            }
         }
      };

   protected:
      pool() = default;
      virtual ~pool() = default;

      // create a new T
      [[nodiscard]] virtual auto v_create() const -> std::unique_ptr< T > = 0;
      [[nodiscard]] virtual auto v_is_valid( T& ) const noexcept -> bool = 0;
      virtual void v_on_return( T& ) const noexcept {}
      virtual void v_on_discard( T& ) const noexcept {}

   private:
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
               m_items.emplace_back( std::move( item ) );
               slot.release();
               return;
            }
            catch( ... ) {
               up.reset( item.release() );
            }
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
            return {};
         }
         return item;
      }

   public:
      pool( const pool& ) = delete;
      pool( pool&& ) = delete;
      void operator=( const pool& ) = delete;
      void operator=( pool&& ) = delete;

      static void attach( const std::shared_ptr< T >& sp, std::weak_ptr< pool >&& p ) noexcept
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
            --old_pool->m_borrowed;
            ++new_pool->m_borrowed;
         }
         else if( old_pool ) {
            const std::lock_guard lock( old_pool->m_mutex );
            --old_pool->m_borrowed;
         }
         else if( new_pool ) {
            const std::lock_guard lock( new_pool->m_mutex );
            ++new_pool->m_borrowed;
         }
         d->m_pool = std::move( p );
      }

      static void detach( const std::shared_ptr< T >& sp ) noexcept
      {
         attach( sp, {} );
      }

   protected:
      template< typename Before, typename Initialize >
      [[nodiscard]] auto acquire( Before before, Initialize initialize ) -> std::shared_ptr< T >
      {
         for( ;; ) {
            reservation slot( *this );
            std::shared_ptr< T > item;
            {
               const std::lock_guard lock( m_mutex );
               if( m_items.empty() ) {
                  slot.reserve( m_creating );
               }
               else {
                  item = std::move( m_items.back() );
                  m_items.pop_back();
                  slot.reserve( m_processing );
               }
            }

            if( !item ) {
               before();
               item = create_candidate( initialize );
               if( !item ) {
                  return {};
               }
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

   public:
      [[nodiscard]] auto get() -> std::shared_ptr< T >
      {
         return acquire( [] {}, []( T& ) {} );
      }

      [[nodiscard]] auto statistics() const noexcept -> pool_statistics
      {
         const std::lock_guard lock( m_mutex );
         return { m_items.size(), m_borrowed, m_creating, m_processing };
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
               m_items.splice( m_items.end(), item );
               slot.release();
            }
            else {
               this->v_on_discard( *item.front() );
               item.clear();
            }
         }
      }
   };

}  // namespace tao::pq::internal

#endif
