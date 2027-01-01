// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXPERIMENTAL_QT_HPP
#define TAO_PQ_EXPERIMENTAL_QT_HPP

#include <algorithm>
#include <chrono>
#include <limits>
#include <memory>
#include <stdexcept>

#include <QObject>
#include <QPointer>
#include <QSocketNotifier>
#include <QTimer>

#include <tao/pq/experimental/task_group.hpp>
#include <tao/pq/socket_interest.hpp>

namespace tao::pq::internal
{
   class qt_registration
   {
      // A receiver can destroy its registration from a notifier or timer
      // callback. Keep those QObjects alive until Qt finishes dispatch.
      struct events final : QObject
      {
         QSocketNotifier reader{ QSocketNotifier::Read };
         QSocketNotifier writer{ QSocketNotifier::Write };
         QTimer timer;
         group_request* receiver;
         bool dispatching = false;
         bool scheduled = false;

         explicit events( group_request& request )
            : receiver( &request )
         {
            timer.setSingleShot( true );
            timer.setTimerType( Qt::PreciseTimer );
            connect( &reader, &QSocketNotifier::activated, this, [ this ] { dispatch( false ); } );
            connect( &writer, &QSocketNotifier::activated, this, [ this ] { dispatch( false ); } );
            connect( &timer, &QTimer::timeout, this, [ this ] { dispatch( true ); } );
         }

         void dispatch( const bool timeout ) noexcept
         {
            dispatching = true;
            if( timeout ) {
               receiver->timeout();
            }
            else {
               receiver->ready();
            }
            dispatching = false;
            if( !receiver ) {
               deleteLater();
            }
         }
      };

      std::unique_ptr< events > m_events;

   public:
      using context_type = QPointer< QObject >;

      qt_registration( const context_type& context, group_request& receiver )
      {
         if( !context ) {
            throw std::logic_error( "Qt task group context was destroyed" );
         }
         m_events = std::make_unique< events >( receiver );
      }

      ~qt_registration()
      {
         if( m_events->dispatching ) {
            m_events.release()->receiver = nullptr;
         }
      }

      void schedule()
      {
         m_events->scheduled = true;
         QTimer::singleShot( 0, m_events.get(), [ state = m_events.get() ] {
            if( state->scheduled ) {
               state->dispatch( false );
            }
         } );
      }

      void watch( const socket_interest interest, const group_deadline deadline )
      {
         m_events->reader.setSocket( interest.socket );
         m_events->writer.setSocket( interest.socket );
         m_events->reader.setEnabled( interest.read );
         m_events->writer.setEnabled( interest.write );
         if( deadline ) {
            using namespace std::chrono;
            const auto delay = ceil< milliseconds >( *deadline - group_clock::now() );
            m_events->timer.start( std::clamp( delay, 0ms, milliseconds( std::numeric_limits< int >::max() ) ) );
         }
      }

      void stop() noexcept
      {
         m_events->scheduled = false;
         m_events->reader.setEnabled( false );
         m_events->writer.setEnabled( false );
         m_events->timer.stop();
      }
   };

}  // namespace tao::pq::internal

namespace tao::pq::qt
{
   class task_group final
      : public internal::basic_task_group< internal::qt_registration >
   {
      QObject m_lifetime;

   public:
      explicit task_group( QObject* context )
         : basic_task_group( context )
      {
         QObject::connect( context, &QObject::destroyed, &m_lifetime, [ this ] { abandon(); } );
      }
   };

}  // namespace tao::pq::qt

#endif
