// Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/connection.hpp>

#include <array>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/exception.hpp>
#include <tao/pq/internal/callback_guard.hpp>
#include <tao/pq/internal/config.hpp>
#include <tao/pq/internal/direct_parameter_traits.hpp>
#include <tao/pq/internal/log.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/internal/recursion_guard.hpp>
#include <tao/pq/notice.hpp>
#include <tao/pq/notification.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

#include "internal/connection_receive.hpp"

namespace tao::pq
{
   using events = log::connection_t;

   namespace internal
   {
      // Even execute()'s constraints would instantiate the application's string_view traits.
      struct notification_text
      {
         std::string_view value;
      };
   }  // namespace internal

#if TAOPQ_USE_EXPLICIT_TEXT_LENGTHS
   template<>
   struct parameter_traits< internal::notification_text >
      : internal::explicit_text_format< internal::explicit_text_parameter<> >
   {
      explicit parameter_traits( const internal::notification_text text )
         : internal::explicit_text_format< internal::explicit_text_parameter<> >( text.value )
      {}
   };
#else
   template<>
   struct parameter_traits< internal::notification_text >
      : internal::owned_text_helper
   {
      explicit parameter_traits( const internal::notification_text text )
      {
         // notify() has validated the text. libpq still needs a terminator.
         static_cast< void >( internal::checked_parameter_length( text.value.size() ) );
         m_text.assign( text.value );
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::invalid;
      }
   };
#endif

   void connection::dispatch_notices( const std::span< const pq::notice > notices ) const noexcept
   {
      // Explicit notification reads already hold the same guard.
      const internal::callback_guard guard( *this );
      for( const auto& n : notices ) {
         if( !m_pgconn ) {
            break;
         }
         const auto handler = notice_handler();
         if( m_log && m_log->connection.notice ) {
            internal::connection_log( *this ).invoke( &events::notice, *this, n );
         }
         else if( !handler ) {
            // A preceding callback reset the last listener for this batch.
            std::fputs( n.message.c_str(), stderr );
         }
         if( handler && m_pgconn ) {
            try {
               ( *handler )( n );
            }
            catch( ... ) {
               if( !m_notice_exception ) {
                  m_notice_exception = std::current_exception();
               }
            }
         }
      }
   }

   void connection::set_notice_handler( notice_callback handler )
   {
      if( handler ) {
         m_notice_handler = std::make_shared< const notice_callback >( std::move( handler ) );
      }
      else {
         reset_notice_handler();
      }
   }

   void connection::set_notification_handler( notification_callback handler )
   {
      if( !handler ) {
         reset_notification_handler();
         return;
      }
      m_notification_handler = std::make_shared< const notification_callback >( std::move( handler ) );
   }

   auto connection::notification_handler_impl( const std::string_view channel ) const noexcept -> std::shared_ptr< const notification_callback >
   {
      const auto it = m_notification_handlers.find( channel );
      if( it != m_notification_handlers.end() ) {
         return it->second;
      }
      return {};
   }

   void connection::set_notification_handler_impl( const std::string_view channel, notification_callback handler )
   {
      set_notification_handler_impl( channel, handler ? std::make_shared< const notification_callback >( std::move( handler ) ) : nullptr );
   }

   void connection::set_notification_handler_impl( const std::string_view channel, std::shared_ptr< const notification_callback > snapshot )
   {
      if( !snapshot || !*snapshot ) {
         reset_notification_handler_impl( channel );
         return;
      }
      if( const auto it = m_notification_handlers.find( channel ); it != m_notification_handlers.end() ) {
         // Release the old callable only after the map update has completed.
         it->second.swap( snapshot );
      }
      else {
         m_notification_handlers.emplace( channel, std::move( snapshot ) );
      }
   }

   void connection::reset_notification_handler_impl( const std::string_view channel ) noexcept
   {
      const auto it = m_notification_handlers.find( channel );
      if( it != m_notification_handlers.end() ) {
         // Extract the node first because destroying the handler can re-enter the map.
         static_cast< void >( m_notification_handlers.extract( it ) );
      }
   }

   void connection::listen_impl( const std::string_view channel )
   {
      connection::execute( std::format( "LISTEN {}", connection::escape_identifier( channel ).get() ) );
   }

   void connection::unlisten_impl( const std::string_view channel )
   {
      connection::execute( std::format( "UNLISTEN {}", connection::escape_identifier( channel ).get() ) );
   }

   void connection::notify_impl( const std::string_view channel, const std::string_view payload )
   {
      connection::execute( "SELECT pg_catalog.pg_notify( $1, $2 )", internal::notification_text{ channel }, internal::notification_text{ payload } );
   }

   void connection::dispatch_notifications_impl( const notification_delivery mode )
   {
      const internal::recursion_guard guard( m_dispatching, "recursive notification delivery" );
      if( mode == notification_delivery::read_input ) {
         consume_input_impl();
      }

      // Releasing an active transaction, pipeline or COPY object can close the connection.
      while( m_pgconn ) {
         auto pgnotify = receive( [ this ] {
            return std::unique_ptr< PGnotify, decltype( &PQfreemem ) >( PQnotifies( m_pgconn.get() ), &PQfreemem );
         } );
         if( !pgnotify ) {
            return;
         }
         const notification notify( pgnotify.release() );
         // Select both handlers before any callback can change the registrations.
         const std::array handlers{ notification_handler(), notification_handler( notify.channel() ) };
         internal::connection_log( *this ).invoke( &events::notification, *this, notify );
         for( const auto& handler : handlers ) {
            if( !m_pgconn || !handler ) {
               continue;
            }
            try {
               ( *handler )( notify );
            }
            catch( ... ) {
               // Automatic delivery must not interrupt a pending database response.
               if( mode != notification_delivery::automatic ) {
                  throw;
               }
               if( !m_notification_exception ) {
                  m_notification_exception = std::current_exception();
               }
            }
         }
      }
      throw pq::connection_error( "connection closed during notification delivery" );
   }

   void connection::dispatch_notifications()
   {
      check_protocol_access();
      dispatch_notifications_impl( notification_delivery::buffered );
   }

   void connection::read_and_dispatch_notifications()
   {
      check_protocol_access();
      dispatch_notifications_impl( notification_delivery::read_input );
   }

}  // namespace tao::pq
