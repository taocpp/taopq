// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_ASIO_TASK_HPP
#define TAO_PQ_INTERNAL_ASIO_TASK_HPP

#include <concepts>
#include <coroutine>
#include <exception>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include <tao/pq/socket_interest.hpp>
#include <tao/pq/task.hpp>

namespace tao::pq::internal
{
   template< typename Awaiter >
   struct asio_task_awaiter
   {
      Awaiter& awaiter;

      [[nodiscard]] auto await_ready() const noexcept( noexcept( awaiter.await_ready() ) ) -> bool
      {
         return awaiter.await_ready();
      }

      template< typename Promise >
      auto await_suspend( const std::coroutine_handle< Promise > parent ) -> decltype( auto )
      {
         return awaiter.await_suspend( parent );
      }

      auto await_resume() -> decltype( auto )
      {
         return awaiter.await_resume().take();
      }
   };

   template< typename T >
   struct asio_delivery
   {
      using signature = void( std::exception_ptr, asio_delivery );

      // Errors carry no T. Moves inside Asio's completion handler must not
      // throw, even when constructing or extracting the result can throw.
      static constexpr bool direct = std::is_nothrow_move_constructible_v< T >;

      // Allocate the holder instead of invoking T's allocation functions.
      struct holder
      {
         T value;

         explicit holder( T&& result ) noexcept( direct )
            : value( std::move( result ) )
         {}
      };

      std::conditional_t< direct, std::optional< holder >, std::unique_ptr< holder > > storage;

      void store( task_step< T >&& step )
      {
         if constexpr( direct ) {
            storage.emplace( std::move( step ).value() );
         }
         else {
            storage = std::make_unique< holder >( std::move( step ).value() );
         }
      }

      [[nodiscard]] auto take() && -> T
      {
         if( !storage ) {
            throw std::bad_optional_access();
         }
         return T( std::move( storage->value ) );
      }

      // Experimental dependency: Asio's transformed awaiter has our signature
      // as a template argument, so ADL finds this operator after await_transform.
      // The materialized awaiter lives through the entire co_await expression.
      template< typename Awaiter >
         requires std::same_as< decltype( std::declval< Awaiter& >().await_resume() ), asio_delivery >
      friend auto operator co_await( Awaiter&& awaiter ) noexcept
      {
         return asio_task_awaiter< Awaiter >{ awaiter };
      }
   };

   template<>
   struct asio_delivery< void >
   {
      using signature = void( std::exception_ptr );

      void store( task_step< void >&& ) noexcept {}
   };

   template< typename T >
   using asio_signature = typename asio_delivery< T >::signature;

   template< typename Descriptor >
   struct asio_borrowed_socket
   {
      Descriptor socket;

      explicit asio_borrowed_socket( const typename Descriptor::executor_type& executor )
         : socket( executor )
      {}

      asio_borrowed_socket( const asio_borrowed_socket& ) = delete;
      asio_borrowed_socket( asio_borrowed_socket&& ) = delete;
      void operator=( const asio_borrowed_socket& ) = delete;
      void operator=( asio_borrowed_socket&& ) = delete;

      void release()
      {
         if( socket.is_open() ) {
            (void)socket.release();
         }
      }

      ~asio_borrowed_socket()
      {
         release();
      }
   };

   template< typename T, typename Asio >
   struct asio_task_operation
   {
      using descriptor = typename Asio::descriptor;
      using error_code = typename Asio::error_code;
      using system_error = typename Asio::system_error;

      task< T > op;
      // The descriptor must stay put as Asio moves self into the wait.
      // Release it before abandoning the task, even on context shutdown.
      std::unique_ptr< asio_borrowed_socket< descriptor > > watch;
      bool starting = true;

      static void check_cancelled( const auto& self )
      {
         if( self.cancelled() != decltype( self.cancelled() )::none ) {
            throw system_error( Asio::aborted );
         }
      }

      template< typename Self, typename Order >
      void operator()( Self& self, const Order& order, const error_code& read, const error_code& write )
      {
         // The first event cancelled the other wait.
         ( *this )( self, ( order.front() == 0 ) ? read : write );
      }

      template< typename Self >
      void operator()( Self& self, const error_code& error = {} )
      {
         if( std::exchange( starting, false ) ) {
            // Complete asynchronously even if the first poll succeeds.
            Asio::enqueue( self );
            return;
         }

         bool yielded = false;
         socket_interest interest{};
         asio_delivery< T > response;
         std::exception_ptr failure;
         try {
            if( watch ) {
               watch->release();
            }
            if( error ) {
               throw system_error( error );
            }
            check_cancelled( self );
            auto step = op.poll( stop_on_yield );
            if( step.completed() ) {
               response.store( std::move( step ) );
            }
            else {
               // User code can emit cancellation before the next post or wait.
               check_cancelled( self );
               yielded = step.yielded();
               if( !yielded ) {
                  interest = op.interest();
                  if( !watch ) {
                     watch = std::make_unique< asio_borrowed_socket< descriptor > >( self.get_executor() );
                  }
                  watch->socket.assign( interest.socket );
               }
            }
         }
         catch( ... ) {
            failure = std::current_exception();
         }

         // Initiation can move self before throwing. Never try to complete
         // a second time through a potentially moved-from handler.
         if( yielded ) {
            Asio::enqueue( self );
            return;
         }
         if( !failure && ( interest.read || interest.write ) ) {
            auto& socket = watch->socket;
            if( interest.read && interest.write ) {
               Asio::wait_either( socket, self );
            }
            else {
               socket.async_wait( interest.read ? descriptor::wait_read : descriptor::wait_write, std::move( self ) );
            }
            return;
         }

         watch.reset();
         if( failure ) {
            // A wait failure can leave the task pending. Destroy its frame
            // before the handler resumes the caller.
            const auto abandoned = std::move( op );
         }
         if constexpr( std::same_as< T, void > ) {
            self.complete( failure );
         }
         else {
            self.complete( failure, std::move( response ) );
         }
      }
   };

}  // namespace tao::pq::internal

#endif
