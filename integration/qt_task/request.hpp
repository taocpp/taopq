// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_QT_TASK_REQUEST_HPP
#define TAOPQ_INTEGRATION_QT_TASK_REQUEST_HPP

#include <chrono>
#include <optional>

#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>

#include <tao/pq/socket_interest.hpp>
#include <tao/pq/task.hpp>

using clock_type = std::chrono::steady_clock;

void check_deadline( clock_type::time_point deadline );

class TaskRunner final : public QObject
{
   Q_OBJECT

public:
   TaskRunner( tao::pq::task< int > operation,
               clock_type::time_point end,
               QObject* parent = nullptr );

signals:
   void finished( int answer );
   void failed( const QString& message );

private:
   void advance();
   void waitFor( tao::pq::socket_interest interest );

   // Destroy both notifiers before an abandoned task closes its socket.
   std::optional< tao::pq::task< int > > task;
   const clock_type::time_point deadline;
   QSocketNotifier reader{ QSocketNotifier::Read, this };
   QSocketNotifier writer{ QSocketNotifier::Write, this };
   QTimer timeout{ this };
};

#endif
