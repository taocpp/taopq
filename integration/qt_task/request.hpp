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

#include <tao/pq/task.hpp>

using clock_type = std::chrono::steady_clock;

void check_deadline( clock_type::time_point deadline );

class Request final : public QObject
{
   Q_OBJECT

public:
   Request( tao::pq::task< int > operation, clock_type::time_point expiry, QObject* parent = nullptr );

signals:
   void finished( int answer );
   void failed( const QString& message );

private:
   void advance();
   auto pollTask() -> tao::pq::task_step< int >;
   void waitForSocket();

   // Destroy the notifiers before abandoning a pending task can close its socket.
   std::optional< tao::pq::task< int > > task;
   clock_type::time_point deadline;
   QTimer timer{ this };
   QSocketNotifier readNotifier{ QSocketNotifier::Read, this };
   QSocketNotifier writeNotifier{ QSocketNotifier::Write, this };
};

#endif
