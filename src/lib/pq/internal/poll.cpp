// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/internal/poll.hpp>

#include <cctype>
#include <cerrno>
#include <cstring>
#include <format>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <poll.h>
#endif

#include <tao/pq/exception.hpp>
#include <tao/pq/poll.hpp>

namespace tao::pq::internal
{
   namespace
   {
      // LCOV_EXCL_START
      [[nodiscard, maybe_unused]] auto errno_result_to_string( const int e, const char* buffer, int result ) -> std::string
      {
         if( result == 0 ) {
            return buffer;
         }
         return std::format( "unknown error code {}", e );
      }

      [[nodiscard, maybe_unused]] auto errno_result_to_string( const int /*unused*/, const char* /*unused*/, const char* result ) -> std::string
      {
         return result;
      }

      [[nodiscard]] auto errno_to_string( const int e ) -> std::string
      {
         char buffer[ 256 ];
#ifdef _WIN32
#ifdef _MSC_VER
         return errno_result_to_string( e, buffer, strerror_s( buffer, e ) );
#else
         return errno_result_to_string( e, buffer, strerror_s( buffer, sizeof( buffer ), e ) );
#endif
#else
         return errno_result_to_string( e, buffer, strerror_r( e, buffer, sizeof( buffer ) ) );
#endif
      }
      // LCOV_EXCL_STOP

      auto poll_socket( const socket_interest interest, const int timeout_ms, const bool connecting ) -> pq::poll::status
      {
         const short events = ( interest.read ? POLLIN : 0 ) | ( interest.write ? POLLOUT : 0 );
#ifdef _WIN32
         WSAPOLLFD pfd = { static_cast< SOCKET >( interest.socket ), events, 0 };
         constexpr auto name = "WSAPoll";
         const auto result = WSAPoll( &pfd, 1, timeout_ms );
         if( result == SOCKET_ERROR ) {
            const int e = WSAGetLastError();
            if( ( e == WSAEINTR ) && connecting ) {
               return pq::poll::status::again;
            }
            throw network_error( std::format( "WSAPoll() failed: {}", errno_to_string( e ) ) );
         }
#else
         pollfd pfd = { .fd = interest.socket, .events = events, .revents = 0 };
         constexpr auto name = "poll";
         const auto result = ::poll( &pfd, 1, timeout_ms );
         if( result == -1 ) {
            const int e = errno;
            if( ( e != EINTR ) && ( e != EAGAIN ) ) {
               throw network_error( std::format( "poll() failed: {}", errno_to_string( e ) ) );
            }
            return pq::poll::status::again;
         }
#endif
         if( result == 0 ) {
            return pq::poll::status::timeout;
         }
         // Let PQconnectPoll diagnose failures and try alternative addresses.
         if( connecting && ( ( pfd.revents & ( POLLERR | POLLHUP ) ) != 0 ) ) {
            return interest.write ? pq::poll::status::writable : pq::poll::status::readable;
         }
         if( ( pfd.revents & events ) == 0 ) {
            throw network_error( std::format( "{}() failed, events {}, revents {}", name, events, pfd.revents ) );
         }
         return ( ( pfd.revents & POLLIN ) != 0 ) ? pq::poll::status::readable : pq::poll::status::writable;
      }

   }  // namespace

   auto poll_connect( const socket_interest interest, const int timeout_ms ) -> pq::poll::status
   {
      return poll_socket( interest, timeout_ms, true );
   }

   auto poll( const int socket, const bool wait_for_write, const int timeout_ms ) -> pq::poll::status
   {
      return poll_socket( { socket, true, wait_for_write }, timeout_ms, false );
   }
}  // namespace tao::pq::internal
