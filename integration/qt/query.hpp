// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_INTEGRATION_QT_QUERY_HPP
#define TAOPQ_INTEGRATION_QT_QUERY_HPP

#include <exception>
#include <optional>

#include <QDeadlineTimer>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>

#include <tao/pq/connection_attempt.hpp>
#include <tao/pq/query_attempt.hpp>
#include <tao/pq/socket_interest.hpp>

class Query : public QObject
{
   Q_OBJECT

public:
   explicit Query( QObject* parent = nullptr );

   void start( const char* info );

signals:
   void finished( int answer );
   void failed( const QString& message );

private:
   bool isRunning() const noexcept;
   void advance();
   bool connectDatabase();
   auto readResult() -> std::optional< int >;
   void waitForSocket( tao::pq::socket_interest interest );
   void stopWatching();
   void fail( const std::exception& e );
   void reset();
   void checkDeadline() const;

   // Members are destroyed in reverse order. Stop watching before libpq closes the socket.
   std::optional< tao::pq::connection_attempt > attempt;
   std::optional< tao::pq::query_attempt > query;
   QDeadlineTimer deadline;
   QTimer timer{ this };
   QSocketNotifier readNotifier{ QSocketNotifier::Read, this };
   QSocketNotifier writeNotifier{ QSocketNotifier::Write, this };
};

#endif
