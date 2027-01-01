// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXPERIMENTAL_BOOST_ASIO_HPP
#define TAO_PQ_EXPERIMENTAL_BOOST_ASIO_HPP

#include <concepts>
#include <exception>
#include <type_traits>
#include <utility>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/associated_executor.hpp>
#include <boost/asio/associator.hpp>
#include <boost/asio/async_result.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/compose.hpp>
#include <boost/asio/deferred.hpp>
#include <boost/asio/error.hpp>
#include <boost/asio/experimental/parallel_group.hpp>
#include <boost/asio/posix/stream_descriptor.hpp>
#include <boost/asio/post.hpp>
#include <boost/system/error_code.hpp>
#include <boost/system/system_error.hpp>

#include <tao/pq/internal/asio_task.hpp>
#include <tao/pq/task.hpp>

#ifndef BOOST_ASIO_HAS_POSIX_STREAM_DESCRIPTOR
#error "Experimental taoPQ task support requires Asio POSIX descriptors"
#endif

namespace tao::pq::internal
{
   struct boost_asio_driver
   {
      using descriptor = boost::asio::posix::stream_descriptor;
      using error_code = boost::system::error_code;
      using system_error = boost::system::system_error;
      static constexpr auto aborted = boost::asio::error::operation_aborted;

      static void enqueue( auto& self )
      {
         const auto executor = boost::asio::get_associated_executor( self );
         boost::asio::post( executor, std::move( self ) );
      }

      static void wait_either( descriptor& socket, auto& self )
      {
         auto group = boost::asio::experimental::make_parallel_group(
            socket.async_wait( descriptor::wait_read, boost::asio::deferred ),
            socket.async_wait( descriptor::wait_write, boost::asio::deferred ) );
         group.async_wait( boost::asio::experimental::wait_for_one(), std::move( self ) );
      }
   };

   // Each library recognizes its own probe tokens. The real handler can
   // satisfy both concepts, so select its library by associated executor.
   // clang-format off
   template< typename T, typename Token >
      requires boost::asio::completion_token_for< Token, asio_signature< T > > &&
               ( !boost::asio::completion_handler_for< Token, asio_signature< T > > ||
                 std::same_as< boost::asio::associated_executor_t< std::remove_cvref_t< Token > >, boost::asio::any_io_executor > )
   // clang-format on
   struct task_initiation< T, Token >
   {
      static auto start( task< T >&& op, Token& token )
      {
         const auto executor = boost::asio::get_associated_executor( token );
         return boost::asio::async_compose< Token, asio_signature< T > >(
            asio_task_operation< T, boost_asio_driver >{ std::move( op ) }, token, executor );
      }
   };

}  // namespace tao::pq::internal

template< template< typename, typename > class Associator, typename T, typename Self, typename Default >
struct boost::asio::associator< Associator, tao::pq::internal::asio_task_pending< T, tao::pq::internal::boost_asio_driver, Self >, Default >
   : tao::pq::internal::asio_task_associator< Associator, Self, Default >
{};

#endif
