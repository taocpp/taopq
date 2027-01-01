// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_QT_QUERY_HPP
#define TAOPQ_INTEGRATION_QT_QUERY_HPP

#include <optional>

#include <QDeadlineTimer>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>

#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/socket_interest.hpp>

class SumQuery final : public QObject
{
   Q_OBJECT

public:
   explicit SumQuery( QObject* parent = nullptr );

   void start( const char* info, int a, int b );

signals:
   void finished( int answer );
   void failed( const QString& message );

private:
   void checkDeadline() const;
   bool connectDatabase();
   void advance();
   void waitFor( tao::pq::socket_interest interest );

   int left = 0;
   int right = 0;
   QDeadlineTimer deadline;

   // Destroy both notifiers before an abandoned attempt closes its socket.
   std::optional< tao::pq::connection_attempt > connecting;
   std::optional< tao::pq::query_attempt > running;

   QSocketNotifier reader{ QSocketNotifier::Read, this };
   QSocketNotifier writer{ QSocketNotifier::Write, this };
   QTimer timeout{ this };
};

#endif
