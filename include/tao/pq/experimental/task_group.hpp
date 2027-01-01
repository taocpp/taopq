// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXPERIMENTAL_TASK_GROUP_HPP
#define TAO_PQ_EXPERIMENTAL_TASK_GROUP_HPP

#include <chrono>
#include <concepts>
#include <cstddef>
#include <exception>
#include <expected>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include <tao/pq/exception.hpp>
#include <tao/pq/task.hpp>

namespace tao::pq
{
   namespace internal
   {
      using group_clock = std::chrono::steady_clock;
      using group_deadline = std::optional< group_clock::time_point >;

      struct group_request;
      using group_requests = std::list< std::shared_ptr< group_request > >;

      // A registration borrows its receiver. Each notification consumes one
      // registration and can destroy it before returning to the framework.
      struct group_request
      {
         group_requests* owner = nullptr;
         group_requests::iterator position;

         virtual void stop() noexcept = 0;
         virtual void ready() noexcept = 0;
         virtual void timeout() noexcept = 0;
         virtual void fail( std::exception_ptr error ) noexcept = 0;

         void unlink() noexcept
         {
            std::exchange( owner, nullptr )->erase( position );
         }

         void abandon() noexcept
         {
            if( owner ) {
               stop();
               unlink();
            }
         }

      protected:
         ~group_request() = default;
      };

      template< typename Registration >
      class basic_task_group;

   }  // namespace internal

   class request_handle
   {
      template< typename >
      friend class internal::basic_task_group;

      std::weak_ptr< internal::group_request > m_request;

      explicit request_handle( const std::shared_ptr< internal::group_request >& request ) noexcept
         : m_request( request )
      {}

   public:
      request_handle() noexcept = default;

      [[nodiscard]] auto done() const noexcept -> bool
      {
         const auto request = m_request.lock();
         return !request || !request->owner;
      }

      void abandon() const noexcept
      {
         if( const auto request = m_request.lock() ) {
            request->abandon();
         }
      }
   };

   namespace internal
   {
      template< typename Registration, typename T, typename Callback >
      class submitted_task final
         : public group_request
      {
         using result_type = std::expected< T, std::exception_ptr >;

         Callback m_callback;
         std::optional< task< T > > m_task;
         const group_deadline m_deadline;
         Registration m_registration;

         void stop() noexcept override
         {
            m_registration.stop();
         }

         void check_deadline() const
         {
            if( m_deadline && ( group_clock::now() >= *m_deadline ) ) {
               throw timeout_reached( "operation deadline expired" );
            }
         }

         // User code can destroy the group. Drop the task and unlink the
         // request before calling out, while the dispatch still owns us.
         void complete( result_type&& result ) noexcept
         {
            m_task.reset();
            if( owner ) {
               unlink();
               std::invoke( m_callback, std::move( result ) );
            }
         }

         // Arming a watch can fail after registering the socket but before
         // starting its timer. Disarm both before the task closes the socket.
         void reject( std::exception_ptr error ) noexcept
         {
            stop();
            complete( std::unexpected( std::move( error ) ) );
         }

         void fail( std::exception_ptr error ) noexcept override
         {
            const auto keep_alive = *position;
            reject( std::move( error ) );
         }

         void wait()
         {
            check_deadline();
            m_registration.watch( m_task->interest(), m_deadline );
         }

         void timeout() noexcept override
         {
            // An early timer is not socket readiness.
            const auto keep_alive = *position;
            stop();
            try {
               wait();
            }
            catch( ... ) {
               reject( std::current_exception() );
            }
         }

         void ready() noexcept override
         {
            // A nested event loop can abandon the group during poll().
            const auto keep_alive = *position;
            stop();
            try {
               check_deadline();
               auto step = m_task->poll( stop_on_yield );
               if( !owner ) {
                  return;
               }
               if( step.completed() ) {
                  if constexpr( std::same_as< T, void > ) {
                     complete( result_type{} );
                  }
                  else {
                     complete( result_type( std::in_place, std::move( step ).value() ) );
                  }
               }
               else if( step.yielded() ) {
                  check_deadline();
                  schedule();
               }
               else {
                  wait();
               }
            }
            catch( ... ) {
               reject( std::current_exception() );
            }
         }

      public:
         submitted_task( const typename Registration::context_type context, task< T >&& op, const group_deadline deadline, Callback&& callback )
            : m_callback( std::move( callback ) ),
              m_task( std::move( op ) ),
              m_deadline( deadline ),
              m_registration( context, *this )
         {}

         void schedule()
         {
            m_registration.schedule();
         }
      };

      template< typename Registration >
      class basic_task_group
      {
         const typename Registration::context_type m_context;
         group_requests m_requests;

         template< typename T, typename Callback >
         auto start( task< T >&& op, const group_deadline deadline, Callback&& callback ) -> request_handle
         {
            using request = submitted_task< Registration, T, Callback >;
            const auto node = std::make_shared< request >( m_context, std::move( op ), deadline, std::move( callback ) );
            node->position = m_requests.insert( m_requests.end(), node );
            node->owner = &m_requests;
            try {
               node->schedule();
            }
            catch( ... ) {
               node->abandon();
               throw;
            }
            return request_handle( node );
         }

      public:
         explicit basic_task_group( typename Registration::context_type context )
            : m_context( context )
         {}

         basic_task_group( const basic_task_group& ) = delete;
         void operator=( const basic_task_group& ) = delete;

         ~basic_task_group()
         {
            abandon();
         }

         [[nodiscard]] auto empty() const noexcept -> bool
         {
            return m_requests.empty();
         }

         void abandon() noexcept
         {
            // Disarm all callbacks before destroying any application state.
            group_requests pending;
            pending.splice( pending.end(), m_requests );
            for( const auto& node : pending ) {
               node->owner = nullptr;
               node->stop();
            }
         }

         template< typename T, typename Callback >
            requires std::invocable< Callback&, std::expected< T, std::exception_ptr > >
         auto submit( task< T > op, Callback callback ) -> request_handle
         {
            return start( std::move( op ), std::nullopt, std::move( callback ) );
         }

         template< typename T, typename Callback >
            requires std::invocable< Callback&, std::expected< T, std::exception_ptr > >
         auto submit( task< T > op, group_clock::time_point deadline, Callback callback ) -> request_handle
         {
            return start( std::move( op ), deadline, std::move( callback ) );
         }
      };

      template< typename Success, typename T >
      concept task_success = ( std::same_as< T, void > ? std::invocable< Success& > : std::invocable< Success&, T > );

      template< typename Group, typename Error, typename Completion = std::nullptr_t >
      class task_submitter
      {
         Group& m_group;
         Error m_error;
         [[no_unique_address]] Completion m_completion;

         template< typename T, typename Success >
         auto adapt( Success&& success ) const
         {
            return [ success = std::move( success ), error = m_error, completion = m_completion ]( std::expected< T, std::exception_ptr >&& result ) mutable noexcept {
               if( !result ) {
                  std::invoke( error, std::move( result ).error() );
                  return;
               }
               try {
                  if constexpr( std::same_as< T, void > ) {
                     std::invoke( success );
                  }
                  else {
                     std::invoke( success, *std::move( result ) );
                  }
               }
               catch( ... ) {
                  if constexpr( std::same_as< Completion, std::nullptr_t > ) {
                     std::invoke( error, std::current_exception() );
                  }
                  else {
                     std::invoke( completion, std::current_exception() );
                  }
               }
            };
         }

      public:
         task_submitter( Group& group, Error error, Completion completion = nullptr )
            : m_group( group ),
              m_error( std::move( error ) ),
              m_completion( std::move( completion ) )
         {}

         template< typename Handler >
            requires std::copy_constructible< Handler > && std::invocable< Handler&, std::exception_ptr >
         [[nodiscard]] auto on_completion_error( Handler handler ) const
         {
            return task_submitter< Group, Error, Handler >( m_group, m_error, std::move( handler ) );
         }

         template< typename T, typename Success >
            requires task_success< Success, T >
         auto submit( task< T > op, Success success ) const -> request_handle
         {
            return m_group.submit( std::move( op ), adapt< T >( std::move( success ) ) );
         }

         template< typename T, typename Success >
            requires task_success< Success, T >
         auto submit( task< T > op, group_clock::time_point deadline, Success success ) const -> request_handle
         {
            return m_group.submit( std::move( op ), deadline, adapt< T >( std::move( success ) ) );
         }

         auto submit( task< void > op ) const -> request_handle
         {
            return submit( std::move( op ), [] {} );
         }

         auto submit( task< void > op, group_clock::time_point deadline ) const -> request_handle
         {
            return submit( std::move( op ), deadline, [] {} );
         }
      };

   }  // namespace internal

   template< typename Group, typename Error >
      requires std::copy_constructible< Error > && std::invocable< Error&, std::exception_ptr >
   [[nodiscard]] auto with_error_handler( Group& group, Error error )
   {
      return internal::task_submitter< Group, Error >( group, std::move( error ) );
   }

}  // namespace tao::pq

#endif
