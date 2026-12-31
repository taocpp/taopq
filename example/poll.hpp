// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_EXAMPLE_MULTIPLEXED_POLL_HPP
#define TAOPQ_EXAMPLE_MULTIPLEXED_POLL_HPP

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <cerrno>
#include <poll.h>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>

#include <libpq-fe.h>

#include <tao/pq/socket_interest.hpp>

namespace multiplexed
{
   inline void check_deadline( const pg_usec_time_t deadline )
   {
      if( PQgetCurrentTimeUSec() >= deadline ) {
         throw std::runtime_error( "operation deadline expired" );
      }
   }

   struct operation
   {
      pg_usec_time_t deadline;
      std::optional< tao::pq::socket_interest > interest = std::nullopt;
      bool finished = false;
      bool notified = false;

      // A live operation can run until it asks to wait for socket readiness.
      [[nodiscard]] auto ready() const noexcept -> bool
      {
         return !finished && !interest;
      }

      void wait( const tao::pq::socket_interest next )
      {
         if( ( next.socket < 0 ) || !( next.read || next.write ) ) {
            throw std::logic_error( "invalid socket interest" );
         }
         notified = false;
         interest = next;
      }

      void finish() noexcept
      {
         interest.reset();
         notified = false;
         finished = true;
      }
   };

   // A snapshot lives for just one wait. No user code runs between building
   // the descriptor list and delivering its events to the original owners.
   template< std::size_t N >
   struct registrations
   {
#ifdef _WIN32
      using descriptor = WSAPOLLFD;
#else
      using descriptor = pollfd;
#endif
      std::array< descriptor, N > sockets{};
      std::array< operation*, N > owners{};
      std::size_t count = 0;
      bool runnable = false;
      pg_usec_time_t deadline = std::numeric_limits< pg_usec_time_t >::max();

      explicit registrations( operation* const ( &operations )[ N ] )
      {
         for( auto* op : operations ) {
            if( op->finished ) {
               continue;
            }

            deadline = std::min( deadline, op->deadline );
            if( !op->interest ) {
               runnable = true;
               continue;
            }

            const auto [ socket, read, write ] = *op->interest;
            auto& fd = sockets[ count ];
            fd.fd = static_cast< decltype( fd.fd ) >( socket );
            fd.events = static_cast< short >( ( read ? POLLIN : 0 ) | ( write ? POLLOUT : 0 ) );
            owners[ count++ ] = op;
         }
      }

      void deliver() const
      {
         for( std::size_t i = 0; i < count; ++i ) {
            // Let libpq diagnose errors and hangups as well as ordinary I/O.
            if( sockets[ i ].revents != 0 ) {
               owners[ i ]->interest.reset();
               owners[ i ]->notified = true;
            }
         }
      }
   };

   template< std::size_t N >
   auto next_turn( operation* const ( &operations )[ N ] ) -> bool
   {
      registrations< N > watches( operations );
      if( !watches.runnable && ( watches.count == 0 ) ) {
         return false;
      }

      while( true ) {
         const auto now = PQgetCurrentTimeUSec();
         if( now >= watches.deadline ) {
            throw std::runtime_error( "operation deadline expired" );
         }
         if( watches.count == 0 ) {
            return true;
         }

         // Check ready peers even when a local continuation needs no wait.
         const auto remaining = watches.deadline - now;
         const auto ms = 1 + ( remaining - 1 ) / 1000;
         const int timeout = watches.runnable ? 0 : static_cast< int >( std::min< pg_usec_time_t >( ms, std::numeric_limits< int >::max() ) );
#ifdef _WIN32
         const int result = WSAPoll( watches.sockets.data(), static_cast< ULONG >( watches.count ), timeout );
         if( ( result < 0 ) && ( WSAGetLastError() == WSAEINTR ) ) {
            continue;
         }
#else
         const int result = ::poll( watches.sockets.data(), static_cast< nfds_t >( watches.count ), timeout );
         if( ( result < 0 ) && ( errno == EINTR ) ) {
            continue;
         }
#endif

         if( result < 0 ) {
            throw std::runtime_error( "socket wait failed" );
         }
         if( ( result == 0 ) && !watches.runnable ) {
            continue;
         }
         if( PQgetCurrentTimeUSec() >= watches.deadline ) {
            throw std::runtime_error( "operation deadline expired" );
         }

         watches.deliver();
         return true;
      }
   }
}  // namespace multiplexed

#endif
