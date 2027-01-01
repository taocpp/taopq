// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXPERIMENTAL_ASIO_HPP
#define TAO_PQ_EXPERIMENTAL_ASIO_HPP

#include <concepts>
#include <exception>
#include <system_error>
#include <type_traits>
#include <utility>

#include <asio/any_io_executor.hpp>
#include <asio/associated_executor.hpp>
#include <asio/associator.hpp>
#include <asio/async_result.hpp>
#include <asio/awaitable.hpp>
#include <asio/compose.hpp>
#include <asio/deferred.hpp>
#include <asio/error.hpp>
#include <asio/experimental/parallel_group.hpp>
#include <asio/posix/stream_descriptor.hpp>
#include <asio/post.hpp>

#include <tao/pq/internal/asio_task.hpp>
#include <tao/pq/task.hpp>

#ifndef ASIO_HAS_POSIX_STREAM_DESCRIPTOR
#error "Experimental taoPQ task support requires Asio POSIX descriptors"
#endif

namespace tao::pq::internal
{
   struct asio_driver
   {
      using descriptor = asio::posix::stream_descriptor;
      using error_code = std::error_code;
      using system_error = std::system_error;
      static constexpr auto aborted = asio::error::operation_aborted;

      static void enqueue( auto& self )
      {
         const auto executor = asio::get_associated_executor( self );
         asio::post( executor, std::move( self ) );
      }

      static void wait_either( descriptor& socket, auto& self )
      {
         auto group = asio::experimental::make_parallel_group(
            socket.async_wait( descriptor::wait_read, asio::deferred ),
            socket.async_wait( descriptor::wait_write, asio::deferred ) );
         group.async_wait( asio::experimental::wait_for_one(), std::move( self ) );
      }
   };

   // Each library recognizes its own probe tokens. The real handler can
   // satisfy both concepts, so select its library by associated executor.
   // clang-format off
   template< typename T, typename Token >
      requires asio::completion_token_for< Token, asio_signature< T > > &&
               ( !asio::completion_handler_for< Token, asio_signature< T > > ||
                 std::same_as< asio::associated_executor_t< std::remove_cvref_t< Token > >, asio::any_io_executor > )
   // clang-format on
   struct task_initiation< T, Token >
   {
      static auto start( task< T >&& op, Token& token )
      {
         const auto executor = asio::get_associated_executor( token );
         return asio::async_compose< Token, asio_signature< T > >(
            asio_task_operation< T, asio_driver >{ std::move( op ) }, token, executor );
      }
   };

}  // namespace tao::pq::internal

template< template< typename, typename > class Associator, typename T, typename Self, typename Default >
struct asio::associator< Associator, tao::pq::internal::asio_task_pending< T, tao::pq::internal::asio_driver, Self >, Default >
   : tao::pq::internal::asio_task_associator< Associator, Self, Default >
{};

#endif
