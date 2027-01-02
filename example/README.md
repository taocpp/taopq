# Examples

[Build and run](#build-and-run) · [Framework integrations](../doc/Integrations.md) · [Use the code in your application](#use-the-code-in-your-application)

## Queries and connections

| Task | Source | Manual |
|---|---|---|
| Connect and print the server version | [get_version](../example/get_version/main.cpp) | [Connections](../doc/Connection.md#creating-a-connection) |
| Bind values, recover from a duplicate and read nullable columns | [tutorial](../example/tutorial/main.cpp) | [Tutorial](../doc/Getting-Started.md) |
| Open an idle session with a deadline, borrow it for a transaction and return it | [pool_checkout](../example/pool_checkout/main.cpp) | [Connection pool](../doc/Connection-Pool.md#borrowing-connections) |
| Replay a reservation after a simulated serialization failure | [transaction_retry](../example/transaction_retry/main.cpp) | [Transaction replay](../doc/Transaction.md#replaying-a-reservation) |

## Working with data

| Task | Source | Manual |
|---|---|---|
| Distinguish `name` from `Name` in a query result | [column_names](../example/column_names/main.cpp) | [Column names](../doc/Result.md#column-names) |
| Bind a range of structs with `bind_rows()` and collect the returned rows | [aggregate_readers](../example/aggregate_readers/main.cpp) | [Aggregates](../doc/Aggregate-Support.md) |
| Bind a struct to a prepared statement and iterate over typed rows | [aggregate_users](../example/aggregate_users/main.cpp) | [Typed rows](../doc/Aggregate-Support.md#example) |
| Write and read typed rows with COPY | [bulk_transfer](../example/bulk_transfer/main.cpp) | [Bulk transfer](../doc/Bulk-Transfer.md#writing-rows) |
| Process a large query result one chunk at a time | [streaming](../example/streaming/main.cpp) | [Streaming](../doc/Transaction.md#streaming-query-results) · [Choosing a chunk size](../doc/Performance.md#choosing-a-chunk-size) |
| Bound queued inserts and recover from a duplicate key | [pipeline](../example/pipeline/main.cpp) | [Pipeline scheduling](../doc/Pipeline.md#running-two-groups-at-a-time) |
| Send a notification and wait for it on a second connection | [listen_notify](../example/listen_notify/main.cpp) | [Notifications](../doc/Notifications.md#receiving-a-notification) |

## Nonblocking operations

| Task | Source | Manual |
|---|---|---|
| Run a transaction under one deadline. Start with `run_query()` | [event_loop](../example/event_loop/main.cpp) | [Query attempts](../doc/Event-Loop.md#running-one-statement) |
| Schedule six queries on two pooled connections. Start with `run()` | [nonblocking_pool](../example/nonblocking_pool/main.cpp) | [Bounded concurrency](../doc/Connection-Pool.md#scheduling-more-requests-than-connections) |
| Cancel a slow query, roll back and reuse the session. Start with `run()` | [cancellation](../example/cancellation/main.cpp) | [Graceful cancellation](../doc/Cancellation.md#graceful-cancellation) |
| Transfer 100,000 rows. See `write_rows()` and `read_rows()` | [nonblocking_copy](../example/nonblocking_copy/main.cpp) | [COPY](../doc/Nonblocking-COPY.md) |
| Use `stream_start()` and `poll_next()` alongside a COPY reader. Start with `run()` | [multiplexed](../example/multiplexed/main.cpp) | [Concurrency](../doc/Event-Loop.md#multiple-concurrent-operations) |

### Framework integrations

To let taoPQ drive a task on your loop, [build a task group example](../doc/Task-Groups.md#build-an-example) for
[GLib](../integration/glib_group/main.cpp), [libevent](../integration/libevent_group/main.cpp),
[libuv](../integration/libuv_group/main.cpp) or [Qt](../integration/qt_group/main.cpp).

For direct Asio awaits or manual drivers, compare the same query driven by individual attempts or a portable `task<int>`.

| Framework | Individual attempts | Coroutine task |
|---|---|---|
| Boost.Asio | [Explicit polling](../doc/Integrations.md#boostasio) | [Direct await (experimental)](../doc/Integrations.md#boostasio-task-example) |
| GLib | [Custom source](../doc/Integrations.md#glib) | [Task source](../doc/Integrations.md#glib-task-example) |
| libevent | [One-shot callbacks](../doc/Integrations.md#libevent) | [Task callbacks](../doc/Integrations.md#libevent-task-example) |
| libuv | [C callbacks](../doc/Integrations.md#libuv) | [Task callbacks](../doc/Integrations.md#libuv-task-example) |
| Qt | [Reusable query](../doc/Integrations.md#qt) | [One runner per task](../doc/Integrations.md#qt-task-example) |

For a longer transfer, see [COPY batches in Boost.Asio](../doc/Integrations.md#copy-batches-in-boostasio). Start with `sum_rows()` in [boost_asio_batch](../integration/boost_asio_batch/main.cpp).

## Build and run

Follow the [tutorial setup](../doc/Getting-Started.md#build-and-run) through
`cmake --preset dev`, including setting `TAOPQ_TEST_CONNECTION_STRING` to a connection
string or URI for a dedicated database. From the checkout root in the same shell, run

```sh
cmake --build --preset dev --target taopq_example_aggregate_readers
ctest --preset dev -R '^aggregate_readers$' -V
```

Look for `Ada - London` and `Grace - unknown` in either order and a passing test.
To run another example, replace `aggregate_readers` in both commands with
the name in the **Source** column. The tutorial deliberately triggers a
duplicate-key error and recovers.

### Transaction replay

Build `taopq_example_transaction_retry` and run
`ctest --preset dev -R '^transaction_retry$' -V`. The first attempt
deliberately raises a serialization failure after both writes. Look for

```text
Retry after attempt 1 (SQLSTATE 40001)
Attempts: 2
Available items: 7
Reserved items: 3
```

The program checks that seven of ten items remain and exactly one
reservation for three items committed.

### Pipeline recovery

Run `ctest --preset dev -R '^pipeline$' -V` after building
`taopq_example_pipeline`. The middle group deliberately inserts `4` twice.
Look for `Duplicate 4 (SQLSTATE 23505)` and `Skipped 5`. The first insert of
`4` rolls back. The next group succeeds and the final query prints
`Committed IDs: 1 2 3 6 7 8`.

### Bounded concurrency

Run `ctest --preset dev -R '^nonblocking_pool$' -V` after building
`taopq_example_nonblocking_pool`. Requests 1 through 6 each return their
input multiplied by seven. They can finish in any order. Look for
`Completed 6 requests.` after the last checkout has been released.

### Cancellation and recovery

Run `ctest --preset dev -R '^cancellation$' -V` after building
`taopq_example_cancellation`. The usual output is

```text
Execution deadline expired. Requesting cancellation.
Query cancelled (SQLSTATE 57014).
Transaction rolled back.
Connection reused successfully. Result: 42
```

If the query finishes before cancellation takes effect, the program reports
completion instead. In either case it verifies that the final query returns
`42` and the PostgreSQL backend PID stays the same.

## Use the code in your application

When run directly, the examples read a libpq connection string or URI from
`TAOPQ_CONNECTION_STRING`. If it is unset or empty, libpq uses its defaults.
Only the example programs read this variable. CTest overrides it with
`TAOPQ_TEST_CONNECTION_STRING` and requires a dedicated test database.

In your own code, pass your [connection settings](../doc/Connection.md#creating-a-connection)
directly to taoPQ.

For the tutorial and synchronous queries, copy just `main.cpp`.
For the other examples, copy the example directory and keep the required
headers in its parent directory.

| Example | Shared headers |
|---|---|
| `listen_notify`, `event_loop`, `nonblocking_copy` | [`attempt.hpp`](../example/attempt.hpp) |
| `multiplexed`, `nonblocking_pool` | [`poll.hpp`](../example/poll.hpp) |
| `cancellation` | [`attempt.hpp`](../example/attempt.hpp) and [`poll.hpp`](../example/poll.hpp) |

When adapting the socket waits to your event loop, preserve the
[readiness checks](../doc/Event-Loop.md#readiness-and-event-triggering)
and choose [deadlines](../doc/Event-Loop.md#notifications-and-deadlines) for your application.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
