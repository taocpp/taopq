# Examples

[Build and run](#build-and-run) · [Framework integrations](#framework-integrations) · [Use the code in your application](#use-the-code-in-your-application)

## Queries and connections

| Task | Source | Manual |
|---|---|---|
| Connect and print the server version | [get_version](../example/get_version/main.cpp) | [Connections](../doc/Connection.md#creating-a-connection) |
| Bind values, recover from a duplicate and read nullable columns | [tutorial](../example/tutorial/main.cpp) | [Tutorial](../doc/Getting-Started.md) |
| Borrow one connection for a transaction and return it to the pool | [pool_checkout](../example/pool_checkout/main.cpp) | [Connection pool](../doc/Connection-Pool.md#borrowing-connections) |

## Working with data

| Task | Source | Manual |
|---|---|---|
| Insert two structs and collect the returned rows in a vector | [aggregate_readers](../example/aggregate_readers/main.cpp) | [Aggregates](../doc/Aggregate-Support.md) |
| Bind a struct to a prepared statement and iterate over typed rows | [aggregate_users](../example/aggregate_users/main.cpp) | [Typed rows](../doc/Aggregate-Support.md#example) |
| Write and read typed rows with COPY | [bulk_transfer](../example/bulk_transfer/main.cpp) | [Bulk transfer](../doc/Bulk-Transfer.md#writing-rows) |
| Process a large query result one chunk at a time | [streaming](../example/streaming/main.cpp) | [Streaming](../doc/Transaction.md#streaming-query-results) |
| Send a notification and wait for it on a second connection | [listen_notify](../example/listen_notify/main.cpp) | [Notifications](../doc/Notifications.md#receiving-a-notification) |

## Nonblocking operations

| Task | Source | Manual |
|---|---|---|
| Run a transaction under one deadline. Start with `query()` | [event_loop](../example/event_loop/main.cpp) | [Event loop](../doc/Event-Loop.md#driving-a-query) |
| Transfer 100,000 rows. See `write_rows()` and `read_rows()` | [nonblocking_copy](../example/nonblocking_copy/main.cpp) | [COPY](../doc/Nonblocking-COPY.md) |
| Stream a query and read COPY rows concurrently. Start with `run()` | [multiplexed](../example/multiplexed/main.cpp) | [Concurrency](../doc/Event-Loop.md#multiple-concurrent-operations) |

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

## Framework integrations

These are standalone CMake projects. Only the integration you build needs
its framework. You can copy the project directory into your own checkout.

| Task | Source | Requirements | CI |
|---|---|---|---|
| [Run a query in a coroutine](../doc/Event-Loop.md#boostasio) | [boost_asio](../integration/boost_asio/main.cpp) | POSIX, Boost 1.85 or newer | Linux |
| [Run a query with callbacks](../doc/Event-Loop.md#libuv) | [libuv](../integration/libuv/main.cpp) | libuv 1.40 or newer, pkg-config | Linux |

[Install taoPQ](../doc/Installation.md#installing-from-source) and the development
files for your chosen framework. Run the commands below from the checkout root,
substituting your installation prefix for `$HOME/.local`. Use the same
`TAOPQ_TEST_CONNECTION_STRING` as [above](#build-and-run). Both programs
print `42`. When running either executable directly, set `TAOPQ_CONNECTION_STRING`.

### Boost.Asio

Start with `query()` in [main.cpp](../integration/boost_asio/main.cpp).
Keep [wait.hpp](../integration/boost_asio/wait.hpp) alongside it when copying
the [Asio project](../integration/boost_asio/CMakeLists.txt).

```sh
cmake -S integration/boost_asio -B build/boost_asio \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/boost_asio
cmake -DEXAMPLE="$PWD/build/boost_asio/boost_asio" -P test/run_example.cmake
```

### libuv

Start with `request::run()` in [main.cpp](../integration/libuv/main.cpp)
for the standalone loop. Follow `advance()` for the callback flow.
The [libuv project](../integration/libuv/CMakeLists.txt) uses its own
[wait.hpp](../integration/libuv/wait.hpp) for poll handles and the timer.

```sh
cmake -S integration/libuv -B build/libuv \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/libuv
cmake -DEXAMPLE="$PWD/build/libuv/libuv_example" -P test/run_example.cmake
```

## Use the code in your application

When run directly, the examples read a libpq connection string or URI from
`TAOPQ_CONNECTION_STRING`. If it is unset or empty, libpq uses its defaults.
Only the example programs read this variable. CTest overrides it with
`TAOPQ_TEST_CONNECTION_STRING` and requires a dedicated test database.

In your own code, pass your [connection settings](../doc/Connection.md#creating-a-connection)
directly to taoPQ.

For the tutorial and synchronous queries, copy just `main.cpp`.
For `multiplexed`, copy the example directory.
For `listen_notify`, `event_loop` and `nonblocking_copy`,
copy the example directory and keep [`attempt.hpp`](../example/attempt.hpp) in its parent directory.
When adapting the socket waits or [multi-socket poller](../example/multiplexed/poll.hpp) to your event loop, preserve the
[readiness checks](../doc/Event-Loop.md#readiness-and-event-triggering)
and choose [deadlines](../doc/Event-Loop.md#notifications-and-deadlines) for your application.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
