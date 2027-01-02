// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TASK_HPP
#define TAO_PQ_TASK_HPP

#include <cassert>
#include <concepts>
#include <coroutine>
#include <exception>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/borrowed_operation.hpp>
#include <tao/pq/internal/is_task.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq
{
   class cancel_attempt;
   class connection_attempt;
   class connection_pool_attempt;
   class deallocate_attempt;
   class describe_attempt;
   class prepare_attempt;
   class query_attempt;
   class transaction_attempt;
   class transaction_finish_attempt;

   struct stop_on_yield_t final
   {
      explicit constexpr stop_on_yield_t() = default;
   };

   inline constexpr stop_on_yield_t stop_on_yield{};

   namespace internal
   {
      // Only optional integration headers define matching specializations.
      template< typename T, typename Token >
      struct task_initiation;

      struct task_yield
      {};

      template< typename T >
      using task_response = std::conditional_t< std::same_as< T, void >, bool, std::optional< T > >;

      // clang-format off
      template< typename T >
      concept task_result = ( std::same_as< T, void > ||
                              ( std::is_object_v< T > &&
                                ( alignof( T ) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__ ) &&
                                std::constructible_from< T, T > ) ) &&
                            !std::same_as< std::remove_cv_t< T >, std::nullopt_t > &&
                            !std::same_as< std::remove_cv_t< T >, std::in_place_t >;

      template< typename A >
      concept task_attempt = std::same_as< A, cancel_attempt > ||
                             std::same_as< A, connection_attempt > ||
                             std::same_as< A, connection_pool_attempt > ||
                             std::same_as< A, deallocate_attempt > ||
                             std::same_as< A, describe_attempt > ||
                             std::same_as< A, prepare_attempt > ||
                             std::same_as< A, query_attempt > ||
                             std::same_as< A, transaction_attempt > ||
                             std::same_as< A, transaction_finish_attempt >;
      // clang-format on

      template< typename T >
      struct task_return
      {
         std::optional< T > value;

         void return_value( T result )
         {
            value.emplace( std::move( result ) );
         }
      };

      template<>
      struct task_return< void >
      {
         void return_void() noexcept {}
      };

      // The awaiter lives in the suspended frame. Only its poll and interest
      // operations need to be accessible through the parent promise.
      struct task_pending
      {
         // Propagate a nested yield without querying the child's socket.
         bool yielded = false;

         task_pending( const task_pending& ) = delete;
         task_pending( task_pending&& ) = delete;
         void operator=( const task_pending& ) = delete;
         void operator=( task_pending&& ) = delete;

         template< typename Promise >
         void await_suspend( const std::coroutine_handle< Promise > parent ) noexcept
         {
            parent.promise().pending = this;
         }

         virtual auto advance() noexcept -> bool = 0;
         [[nodiscard]] virtual auto interest() const -> socket_interest = 0;

      protected:
         task_pending() = default;
         ~task_pending() = default;
      };

      template< typename A >
      class task_awaiter final
         : public task_pending
      {
         A m_attempt;
         using response = decltype( m_attempt.poll() );

         response m_response{};
         std::exception_ptr m_error;

      public:
         explicit task_awaiter( A&& attempt ) noexcept
            : m_attempt( std::move( attempt ) )
         {}

         [[nodiscard]] auto interest() const -> socket_interest override
         {
            return m_attempt.interest();
         }

         [[nodiscard]] auto await_ready() -> bool
         {
            m_response = m_attempt.poll();
            return static_cast< bool >( m_response );
         }

         auto advance() noexcept -> bool override
         {
            try {
               return await_ready();
            }
            catch( ... ) {
               // Deliver failures after suspension at the original co_await.
               m_error = std::current_exception();
               return true;
            }
         }

         auto await_resume() -> decltype( auto )
         {
            if( m_error ) {
               std::rethrow_exception( m_error );
            }
            if constexpr( std::same_as< response, bool > ) {
               return;
            }
            else if constexpr( requires { m_response.has_value(); } ) {
               assert( m_response.has_value() );
               return typename response::value_type( std::move( *m_response ) );
            }
            else {
               return response( std::move( m_response ) );
            }
         }
      };

   }  // namespace internal

   [[nodiscard]] constexpr auto yield() noexcept -> internal::task_yield
   {
      return {};
   }

   template< internal::task_result T >
   class task;

   template< internal::task_result T >
   class [[nodiscard]] task_step final
   {
      friend class task< T >;

      internal::task_response< T > m_result;
      bool m_yielded;

      explicit task_step( internal::task_response< T >&& result )
         : m_result( std::move( result ) ),
           m_yielded( false )
      {}

      explicit task_step( std::nullopt_t, const bool yielded ) noexcept
         : m_result{},
           m_yielded( yielded )
      {}

   public:
      [[nodiscard]] auto completed() const noexcept -> bool
      {
         return static_cast< bool >( m_result );
      }

      [[nodiscard]] auto yielded() const noexcept -> bool
      {
         return m_yielded;
      }

      [[nodiscard]] auto waiting() const noexcept -> bool
      {
         return !completed() && !yielded();
      }

      // The checked accessor intentionally propagates bad_optional_access.
      // NOLINTBEGIN(bugprone-unchecked-optional-access)
      [[nodiscard]] auto value() & -> decltype( auto )
         requires( !std::same_as< T, void > )
      {
         return m_result.value();
      }

      [[nodiscard]] auto value() const& -> decltype( auto )
         requires( !std::same_as< T, void > )
      {
         return m_result.value();
      }

      [[nodiscard]] auto value() && -> decltype( auto )
         requires( !std::same_as< T, void > )
      {
         return std::move( m_result ).value();
      }
      // NOLINTEND(bugprone-unchecked-optional-access)
   };

   template< internal::task_result T >
   class [[nodiscard]] task final
   {
   public:
      struct promise_type
         : internal::task_return< T >
      {
         internal::task_pending* pending = nullptr;
         std::exception_ptr error;

         promise_type() noexcept = default;

         [[nodiscard]] auto get_return_object() noexcept -> task
         {
            return task( handle::from_promise( *this ) );
         }

         [[nodiscard]] auto initial_suspend() const noexcept -> std::suspend_always
         {
            return {};
         }

         [[nodiscard]] auto final_suspend() const noexcept -> std::suspend_always
         {
            return {};
         }

         void unhandled_exception() noexcept
         {
            error = std::current_exception();
         }

         [[nodiscard]] auto await_transform( internal::task_yield ) const noexcept -> std::suspend_always
         {
            return {};
         }

         template< internal::task_attempt A >
         auto await_transform( A&& attempt ) const noexcept
         {
            return internal::task_awaiter( std::forward< A >( attempt ) );
         }

         template< typename Handle, auto Step >
         auto await_transform( internal::borrowed_operation< Handle, Step >&& op ) const noexcept
         {
            return internal::task_awaiter( std::move( op ) );
         }

         template< typename U >
         auto await_transform( task< U >&& child ) const noexcept
         {
            return internal::task_awaiter( std::move( child ) );
         }
      };

   private:
      friend class internal::task_awaiter< task >;

      using handle = std::coroutine_handle< promise_type >;
      handle m_frame;

      explicit task( const handle frame ) noexcept
         : m_frame( frame )
      {}

   public:
      task( const task& ) = delete;
      auto operator=( const task& ) -> task& = delete;

      task( task&& other ) noexcept
         : m_frame( std::exchange( other.m_frame, {} ) )
      {}

      auto operator=( task&& other ) noexcept -> task&
      {
         task incoming( std::move( other ) );
         std::swap( m_frame, incoming.m_frame );
         return *this;
      }

      ~task()
      {
         if( m_frame ) {
            m_frame.destroy();
         }
      }

   private:
      void check_active() const
      {
         if( !m_frame ) {
            throw std::logic_error( "inactive task or recursive poll" );
         }
      }

      enum class status
      {
         waiting,
         yielded,
         completed
      };

      // Stop at every yield. Only the outermost poll decides whether to continue.
      auto advance() noexcept -> status
      {
         auto& pending = m_frame.promise().pending;
         if( !pending || pending->advance() ) {
            pending = nullptr;
            m_frame.resume();
            if( m_frame.done() ) {
               return status::completed;
            }
         }
         // Only yield() suspends without installing a pending operation.
         return ( !pending || pending->yielded ) ? status::yielded : status::waiting;
      }

      auto completed_promise() const -> promise_type&
      {
         auto& promise = m_frame.promise();
         if( promise.error ) {
            std::rethrow_exception( promise.error );
         }
         return promise;
      }

      template< bool Step >
      auto poll_impl()
      {
         using response = std::conditional_t< Step, task_step< T >, internal::task_response< T > >;
         check_active();
         // Detach while running to reject reentry and destroy the frame on
         // every terminal path, including a throwing move of the result.
         task running( std::move( *this ) );
         auto state = running.advance();
         if constexpr( !Step ) {
            while( state == status::yielded ) {
               state = running.advance();
            }
         }
         if( state != status::completed ) {
            m_frame = std::exchange( running.m_frame, {} );
            if constexpr( Step ) {
               return response( std::nullopt, state == status::yielded );
            }
            else {
               return response();
            }
         }
         auto& promise = running.completed_promise();
         if constexpr( std::same_as< T, void > ) {
            return response( true );
         }
         else {
            return response( std::move( promise.value ) );
         }
      }

   public:
      [[nodiscard]] auto poll() & -> internal::task_response< T >
      {
         return poll_impl< false >();
      }

      [[nodiscard]] auto poll( stop_on_yield_t ) & -> task_step< T >
      {
         return poll_impl< true >();
      }

      [[nodiscard]] auto interest() const -> socket_interest
      {
         if( !m_frame || !m_frame.promise().pending ) {
            throw std::logic_error( "task has no pending operation" );
         }
         return m_frame.promise().pending->interest();
      }

      template< typename Token >
      auto operator()( Token&& token ) && -> decltype( internal::task_initiation< T, Token >::start( std::move( *this ), token ) )
      {
         return internal::task_initiation< T, Token >::start( std::move( *this ), token );
      }
   };

   // A child keeps its result or exception in its own frame until await_resume().
   template< typename T >
   class internal::task_awaiter< task< T > > final
      : public internal::task_pending
   {
      task< T > m_child;

   public:
      explicit task_awaiter( task< T >&& child ) noexcept
         : m_child( std::move( child ) )
      {}

      [[nodiscard]] auto interest() const -> socket_interest override
      {
         return m_child.interest();
      }

      [[nodiscard]] auto await_ready() -> bool
      {
         m_child.check_active();
         return advance();
      }

      auto advance() noexcept -> bool override
      {
         const auto state = m_child.advance();
         yielded = ( state == task< T >::status::yielded );
         return state == task< T >::status::completed;
      }

      auto await_resume() -> T
      {
         // Release the frame before the parent continues, even if extraction throws.
         task< T > finished( std::move( m_child ) );
         auto& promise = finished.completed_promise();
         if constexpr( !std::same_as< T, void > ) {
            assert( promise.value.has_value() );
            return T( std::move( *promise.value ) );
         }
      }
   };

   // Keep the specialization here until supported MSVC versions accept the qualified
   // form in tao::pq. MSVC 19.44 and 19.52 reject it with C2888.
   namespace internal
   {
      template< typename T >
      inline constexpr bool is_task< task< T > > = true;

   }  // namespace internal

}  // namespace tao::pq

#endif
