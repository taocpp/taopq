// Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_POOL_HPP
#define TAO_PQ_INTERNAL_POOL_HPP

#include <atomic>
#include <cstddef>
#include <exception>
#include <list>
#include <memory>
#include <mutex>
#include <utility>

namespace tao::pq::internal
{
   template< typename T >
   class pool
      : public std::enable_shared_from_this< pool< T > >
   {
   private:
      std::list< std::shared_ptr< T > > m_items;
      mutable std::mutex m_mutex;
      std::atomic< std::size_t > m_attached = 0;

      struct deleter final
      {
         std::weak_ptr< pool > m_pool;

         void operator()( T* item ) const noexcept
         {
            std::unique_ptr< T > up( item );
            if( const auto p = m_pool.lock() ) {
               --( p->m_attached );
               p->push( up );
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

      void push( std::unique_ptr< T >& up ) noexcept
      {
         this->v_on_return( *up );
         if( !this->v_is_valid( *up ) ) {
            this->v_on_discard( *up );
            return;
         }

         // Keep ownership if allocating the list node or shared control block fails.
         std::unique_ptr< T, deleter > item( up.release() );
         try {
            const std::lock_guard lock( m_mutex );
            m_items.emplace_back( std::move( item ) );
         }
         catch( ... ) {
            this->v_on_discard( *item );
         }
      }

      [[nodiscard]] auto pull() noexcept
      {
         std::shared_ptr< T > nrv;
         const std::lock_guard lock( m_mutex );
         if( !m_items.empty() ) {
            nrv = std::move( m_items.back() );
            m_items.pop_back();
         }
         return nrv;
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
         if( const auto o = d->m_pool.lock() ) {
            --( o->m_attached );
         }
         d->m_pool = std::move( p );
         if( const auto n = d->m_pool.lock() ) {
            ++( n->m_attached );
         }
      }

      static void detach( const std::shared_ptr< T >& sp ) noexcept
      {
         attach( sp, {} );
      }

      // create a new T which is put into the pool when no longer used
      [[nodiscard]] auto create() -> std::shared_ptr< T >
      {
         return create( []( T& ) {} );
      }

   protected:
      template< typename F >
      [[nodiscard]] auto create( F&& initialize ) -> std::shared_ptr< T >
      {
         // Provide shared ownership for initialization, but never return a failed
         // candidate to the idle list through the last owner's deleter.
         const std::shared_ptr< T > c{ v_create().release(), deleter() };
         try {
            initialize( *c );
         }
         catch( ... ) {
            this->v_on_discard( *c );
            throw;
         }
         if( c.use_count() != 1 || !this->v_is_valid( *c ) ) {
            this->v_on_discard( *c );
            return {};
         }
         attach( c, this->weak_from_this() );
         return c;
      }

      [[nodiscard]] auto try_get() -> std::shared_ptr< T >
      {
         while( const auto sp = pull() ) {
            if( this->v_is_valid( *sp ) ) {
               attach( sp, this->weak_from_this() );
               return sp;
            }
            this->v_on_discard( *sp );
         }
         return {};
      }

   public:
      // get an instance from the pool or create a new one if necessary
      [[nodiscard]] auto get() -> std::shared_ptr< T >
      {
         if( auto sp = try_get() ) {
            return sp;
         }
         return create();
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
         return m_attached;
      }

      void erase_invalid()
      {
         // Rotate one entry at a time so other idle connections remain available.
         // Bound the pass even when more connections are returned concurrently.
         std::list< std::shared_ptr< T > > item;
         for( auto remaining = size(); remaining != 0; --remaining ) {
            {
               const std::lock_guard lock( m_mutex );
               if( m_items.empty() ) {
                  break;
               }
               item.splice( item.end(), m_items, m_items.begin() );
            }
            if( this->v_is_valid( *item.front() ) ) {
               const std::lock_guard lock( m_mutex );
               m_items.splice( m_items.end(), item );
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
