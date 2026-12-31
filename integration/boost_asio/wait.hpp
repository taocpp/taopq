// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_BOOST_ASIO_WAIT_HPP
#define TAOPQ_INTEGRATION_BOOST_ASIO_WAIT_HPP

#include <array>
#include <chrono>
#include <stdexcept>
#include <utility>

#include <boost/asio.hpp>
#include <boost/asio/experimental/parallel_group.hpp>
#include <boost/scope/scope_exit.hpp>

#include <tao/pq/socket_interest.hpp>

namespace
{
   namespace asio = boost::asio;
   using clock_type = std::chrono::steady_clock;

   void check_deadline( const clock_type::time_point deadline )
   {
      if( clock_type::now() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   auto wait_for_socket( const tao::pq::socket_interest interest, const clock_type::time_point deadline ) -> asio::awaitable< void >
   {
      using descriptor = asio::posix::stream_descriptor;
      using asio::experimental::make_parallel_group;
      using asio::experimental::wait_for_one;

      const auto executor = co_await asio::this_coro::executor;
      asio::steady_timer timer( executor, deadline );

      // Register afresh on every turn, even if the socket number is unchanged.
      // Release the borrowed descriptor before Asio can close libpq's socket.
      descriptor socket( executor, interest.socket );
      boost::scope::scope_exit release( [ & ] { (void)socket.release(); } );

      // The first event cancels the other waits. Only its error matters.
      boost::system::error_code error;
      if( interest.read && interest.write ) {
         auto group = make_parallel_group(
            socket.async_wait( descriptor::wait_read, asio::deferred ),
            socket.async_wait( descriptor::wait_write, asio::deferred ),
            timer.async_wait( asio::deferred ) );
         const auto [ order, read, write, timeout ] = co_await group.async_wait( wait_for_one(), asio::use_awaitable );
         error = std::array{ read, write, timeout }[ order.front() ];
      }
      else {
         const auto event = interest.read ? descriptor::wait_read : descriptor::wait_write;
         auto group = make_parallel_group(
            socket.async_wait( event, asio::deferred ),
            timer.async_wait( asio::deferred ) );
         const auto [ order, ready, timeout ] = co_await group.async_wait( wait_for_one(), asio::use_awaitable );
         error = std::array{ ready, timeout }[ order.front() ];
      }

      if( error ) {
         throw boost::system::system_error( error );
      }
      check_deadline( deadline );
   }
}  // namespace

#endif
