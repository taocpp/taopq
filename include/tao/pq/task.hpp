// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TASK_HPP
#define TAO_PQ_TASK_HPP

#include <cassert>
#include <concepts>
#include <coroutine>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

// Keep the ownership check independent of which built-in conversions the caller includes.
#include <tao/pq/chrono.hpp>
#include <tao/pq/internal/borrowed_operation.hpp>
#include <tao/pq/internal/is_task.hpp>
#include <tao/pq/result_traits.hpp>
#include <tao/pq/result_traits_aggregate.hpp>
#include <tao/pq/result_traits_array.hpp>
#include <tao/pq/result_traits_optional.hpp>
#include <tao/pq/result_traits_pair.hpp>
#include <tao/pq/result_traits_tuple.hpp>
#include <tao/pq/row.hpp>
#include <tao/pq/socket_interest.hpp>
#include <tao/pq/table_row.hpp>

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
      concept task_result_ownership = !std::same_as< T, row > && !std::same_as< T, field > &&
                                      !std::same_as< T, table_row > && !std::same_as< T, table_field > &&
                                      ( !result_type< T > || self_contained_result_type< T > ) &&
                                      ( !result_container< T, row > || self_contained_result_type< typename T::value_type > );

      template< typename T >
      concept task_result = ( std::same_as< T, void > ||
                              ( std::is_object_v< T > &&
                                ( alignof( T ) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__ ) &&
                                std::constructible_from< T, T > ) ) &&
                            !std::same_as< std::remove_cv_t< T >, std::nullopt_t > &&
                            !std::same_as< std::remove_cv_t< T >, std::in_place_t > &&
                            task_result_ownership< std::remove_cv_t< T > >;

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

         // Moving T itself may require an explicit move constructor.
         // clang-format off
         template< typename U = T >
            requires std::constructible_from< T, U&& > &&
                     ( std::same_as< std::remove_cvref_t< U >, std::remove_cv_t< T > > ||
                       std::convertible_to< U&&, T > )
         // clang-format on
         void return_value( U&& result )
         {
            value.emplace( std::forward< U >( result ) );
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

         virtual auto advance() -> bool = 0;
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

         static constexpr bool optional_response = requires( const response& r ) { r.has_value(); };

         response m_response{};
         std::exception_ptr m_error;

         auto accept_step( auto step ) -> bool
         {
            if( !step.completed() ) {
               yielded = step.yielded();
               return false;
            }
            if constexpr( optional_response ) {
               m_response.emplace( std::move( step ).value() );
            }
            return true;
         }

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
            if constexpr( is_task< A > ) {
               // Only the outermost driver decides whether to honor yields.
               return accept_step( m_attempt.poll( stop_on_yield ) );
            }
            else if constexpr( optional_response ) {
               // Construct the result in place. T need not be assignable.
               if( auto value = m_attempt.poll() ) {
                  m_response.emplace( std::move( *value ) );
                  return true;
               }
               return false;
            }
            else {
               m_response = m_attempt.poll();
               return static_cast< bool >( m_response );
            }
         }

         template< typename Promise >
         void await_suspend( const std::coroutine_handle< Promise > parent ) noexcept
         {
            parent.promise().pending = this;
         }

         auto advance() -> bool override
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
            else if constexpr( optional_response ) {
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
            return internal::task_awaiter< A >( std::forward< A >( attempt ) );
         }

         template< typename Handle, auto Step >
         auto await_transform( internal::borrowed_operation< Handle, Step >&& op ) const noexcept
         {
            return internal::task_awaiter( std::move( op ) );
         }

         template< typename U >
         auto await_transform( task< U >&& child ) const noexcept
         {
            return internal::task_awaiter< task< U > >( std::move( child ) );
         }
      };

   private:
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
      template< bool Step >
      auto poll_impl()
      {
         using response = std::conditional_t< Step, task_step< T >, internal::task_response< T > >;
         if( !m_frame ) {
            throw std::logic_error( "inactive task or recursive poll" );
         }
         // Detach while running to reject reentry and destroy the frame on
         // every terminal path, including a throwing move of the result.
         task running( std::move( *this ) );
         auto& promise = running.m_frame.promise();
         for( ;; ) {
            if( !promise.pending || promise.pending->advance() ) {
               promise.pending = nullptr;
               running.m_frame.resume();
               if( running.m_frame.done() ) {
                  break;
               }
            }
            // Only yield() suspends without installing a pending operation.
            const bool yielded = !promise.pending || promise.pending->yielded;
            if( !Step && yielded ) {
               continue;
            }
            m_frame = std::exchange( running.m_frame, {} );
            if constexpr( Step ) {
               return response( std::nullopt, yielded );
            }
            else {
               return response();
            }
         }
         if( promise.error ) {
            std::rethrow_exception( promise.error );
         }
         if constexpr( std::same_as< T, void > ) {
            return response( true );
         }
         else {
            return response( std::move( promise.value ) );
         }
      }

   public:
      [[nodiscard]] auto poll() & -> std::conditional_t< std::same_as< T, void >, bool, std::optional< T > >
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

   template< typename T >
   inline constexpr bool internal::is_task< task< T > > = true;

}  // namespace tao::pq

#endif
