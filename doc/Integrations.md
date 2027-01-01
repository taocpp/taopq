# Framework integrations

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

To await a taoPQ task directly in Boost.Asio or standalone Asio, see [experimental Asio support](#awaiting-tasks-in-asio).

Choose the example that matches your application's event loop. The examples connect to PostgreSQL, bind `19` and `23` to `SELECT $1::integer + $2` and print `42`.
Each uses a single ten-second deadline for connection setup and the query.
Both `connect_start()` and [`execute_start()`](Event-Loop.md#running-one-statement) return an attempt. When driving an attempt or a [task](Event-Loop.md#composing-attempts-with-coroutines), poll immediately and wait on its current socket interest whenever it needs I/O.
The Boost.Asio task adapter handles polling and socket waits for you.

| Framework | Programming model | Event loop | Socket readiness | Deadline |
|---|---|---|---|---|
| [Boost.Asio tasks](#boostasio-task-example) | Direct task awaits (experimental) | `io_context` | Task adapter | `steady_timer` |
| [Boost.Asio](#boostasio) | Coroutines with explicit polling | `io_context` | `stream_descriptor` | `steady_timer` |
| [GLib](#glib) | Custom event source | `GMainLoop` | Unix descriptor on a `GSource` | Same source's ready time |
| [libevent](#libevent) | One-shot callbacks | `event_base` | `EV_READ` and `EV_WRITE` | Same event's timeout |
| [libuv](#libuv) | C callbacks | `uv_loop_t` | `uv_poll_t` | `uv_timer_t` |
| [libuv tasks](#libuv-task-example) | C callbacks driving a coroutine | `uv_loop_t` | `uv_poll_t` | `uv_timer_t` |
| [Qt](#qt) | Signals and slots | `QCoreApplication` | `QSocketNotifier` | `QTimer` and `QDeadlineTimer` |

| Start reading | Operation state | Completion and errors | Cleanup |
|---|---|---|---|
| [Boost.Asio task `query()`](../integration/boost_asio_task/main.cpp) | taoPQ task frame | `future::get()` returns or rethrows | Adapter releases the descriptor |
| [Boost.Asio `query()`](../integration/boost_asio/main.cpp) | Coroutine frame | `future::get()` returns or rethrows | Scope guard releases the descriptor |
| [GLib `request::advance()`](../integration/glib/main.cpp) | Source callback data | Read the answer or rethrow after the loop returns | Source removal releases the request |
| [libevent `request::advance()`](../integration/libevent/main.cpp) | Stack-allocated `request` | `run()` returns or rethrows after dispatch | Each callback frees its one-shot event before polling |
| [libuv `request::advance()`](../integration/libuv/main.cpp) | `request` object | `run()` returns or rethrows after cleanup | Stop polling, then drain close callbacks |
| [libuv task `query()`](../integration/libuv_task/main.cpp) | taoPQ task frame | `run()` returns or rethrows after cleanup | Stop polling, then drain close callbacks |
| [Qt `Query::advance()`](../integration/qt/query.cpp) | `Query` object | `finished` or `failed` signal | Disable notifiers and reset before signaling |

## Build and run

Each directory is a standalone CMake project. Copy just the one you need.
[Install taoPQ](Installation.md#installing-from-source) and the development files listed for your framework.
The framework dependencies are optional. Linux CI checks both a successful query and rejection of an invalid connection option for each example.

The commands below use a POSIX shell in the taoPQ checkout root. Replace `$HOME/.local` with your installation prefix.
Set [`TAOPQ_TEST_CONNECTION_STRING`](Getting-Started.md#build-and-run) for a dedicated test database.
The [launcher](../test/run_example.cmake) checks that setting and passes it to the example.
When running an executable directly, set `TAOPQ_CONNECTION_STRING` or use libpq's defaults.

## Awaiting tasks in Asio

**Experimental.** Changes in taoPQ or either Asio library can break direct awaiting at any time, including in patch releases.
The [compatibility guarantees](Development.md#compatibility) still cover the framework-independent [task API](Event-Loop.md#composing-attempts-with-coroutines).

On POSIX, include the matching header before using a task in an Asio coroutine. Each header includes `<tao/pq/task.hpp>`.

| Library | Header |
|---|---|
| Boost.Asio | `<tao/pq/experimental/boost_asio.hpp>` |
| Standalone Asio | `<tao/pq/experimental/asio.hpp>` |

Use the default `any_io_executor` and an event loop with POSIX stream descriptors. Start with Boost 1.82 or newer, or standalone Asio 1.27 or newer.
The integration depends on how Asio transforms an awaited operation. A version number alone cannot guarantee compatibility.

Keep the database code independent of Asio. For example, call the [`answer()` task](Event-Loop.md#composing-attempts-with-coroutines) from a Boost.Asio coroutine.

```c++
#include <tao/pq/experimental/boost_asio.hpp>

auto query( tao::pq::connection& c )
   -> boost::asio::awaitable< int >
{
   co_return co_await answer( c );
}
```

For standalone Asio, change the header and use `asio::awaitable<int>`.
To include both headers in one translation unit, the Asio libraries themselves must coexist.
For example, with Boost 1.92 and standalone Asio 1.38.2, define `BOOST_ASIO_ENABLE_VERSION_NAMESPACE` consistently across the program before including any Asio header. This separates their internal helper names.

### Results and execution

Await a temporary with `co_await make_task()`. For a named task, use `co_await std::move( op )`. Remove any existing socket registration before transferring a pending task.
The operation takes ownership of the task. The result is `T`, including `void`. Both move-only types and non-default-constructible types such as [`result`](Result.md) work.
Exceptions from the task or result extraction propagate at the await expression.
Await individual attempts inside a taoPQ task. Direct awaiting in Asio applies only to tasks. The task's call operator is an implementation detail for Asio. Other completion tokens are unsupported.

Asio posts the first poll to the coroutine's executor, even for an immediately ready task.
After each pending poll the operation waits for either requested socket event. It releases the borrowed descriptor before polling again.
Nested taoPQ tasks share this driver. There is no additional `co_spawn()`.
The first socket wait allocates descriptor storage that the operation reuses. A result with a potentially throwing move needs separate storage for delivery. Asio can also allocate memory.
Keep [borrowed data](Event-Loop.md#task-results-and-lifetime) alive and serialize access, including cancellation, on the event-loop thread or a strand.

### Cancellation and failure

The application controls deadlines. The driver checks for terminal Asio cancellation before each poll and before starting each socket wait. Cancellation at either check or during a wait abandons the task and reports Asio's `operation_aborted`.
Cancellation and other descriptor errors throw `boost::system::system_error` in Boost.Asio or `std::system_error` in standalone Asio.
Cancellation cannot interrupt a running poll or [cancel a PostgreSQL command](Cancellation.md#choosing-a-cancellation-strategy). A completed operation can win a race with cancellation.
Exceptions from initiating Asio operations, such as allocation failure, can escape the event loop. Destroying the context with a wait outstanding abandons the task without resuming the caller.

Abandonment can close the connection and leave the outcome of a write unknown. If you need a [commit outcome](Event-Loop.md#handling-an-in-flight-commit), drive the commit separately.
For control over every socket wait and deadline, see the [explicit Boost.Asio example](#boostasio).

### Boost.Asio task example

Build the [task project](../integration/boost_asio_task/CMakeLists.txt) on POSIX with Boost 1.85 or newer.

```sh
cmake -S integration/boost_asio_task -B build/boost_asio_task \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/boost_asio_task
cmake -DEXAMPLE="$PWD/build/boost_asio_task/boost_asio_task" \
  -P test/run_example.cmake
```

In [main.cpp](../integration/boost_asio_task/main.cpp), `query()` owns the connection string and awaits both database operations without using Asio.
The Asio coroutine `run()` awaits the whole task. You can use the same `co_await` expression in an existing Asio coroutine.

`request()` starts `run()` and a ten-second timer together. `wait_for_one()` cancels the other operation even when the first one fails, so a connection error returns promptly.
If the timer wins, Asio requests cancellation of the pending task. The timer cannot interrupt a poll, so `query()` checks the same deadline before each start and `request()` checks it before returning the answer.

For standalone Asio, keep `query()` unchanged. Use the standalone adapter and Asio headers, replace `boost::asio` with `asio` and use `std::system_error` from `<system_error>`. Remove the Boost namespace alias and replace the Boost dependency in CMake with the standalone headers.

## Boost.Asio

Use the [Asio project](../integration/boost_asio/CMakeLists.txt) on POSIX with Boost 1.85 or newer.

```sh
cmake -S integration/boost_asio -B build/boost_asio \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/boost_asio
cmake -DEXAMPLE="$PWD/build/boost_asio/boost_asio" -P test/run_example.cmake
```

In [main.cpp](../integration/boost_asio/main.cpp), `co_spawn()` returns a future. Run the event loop before calling `get()` so the coroutine can finish on the same thread.
The local `complete()` coroutine drives both attempts with the same wait loop. In an existing coroutine, use `co_await query(info)` to receive the answer directly.

The [wait helpers](../integration/boost_asio/wait.hpp) register each requested direction and start a timer for the remaining time.
Asio's `wait_for_one()` cancels the other waits on the first completion. The coroutine checks that completion for errors and checks the deadline even on socket readiness.
A scope guard calls `release()` on every exit so the Asio descriptor cannot close libpq's socket.

## GLib

The [GLib project](../integration/glib/CMakeLists.txt) requires Unix, GLib 2.36 or newer and pkg-config. It runs without GTK or a display server.

```sh
cmake -S integration/glib -B build/glib \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/glib
cmake -DEXAMPLE="$PWD/build/glib/glib_example" -P test/run_example.cmake
```

[One custom source](../integration/glib/wait.hpp) handles both socket readiness and the deadline.
An initial [ready time](https://docs.gtk.org/glib/method.Source.set_ready_time.html) of zero lets GLib call [`request::advance()`](../integration/glib/main.cpp) without waiting for I/O.
When the connection is ready, `advance()` submits the statement once, checking the deadline before and after `execute_start()`.
It polls the query immediately so a ready result needs no further dispatch.

When an attempt needs I/O, `watch()` registers the [borrowed descriptor](https://docs.gtk.org/glib/method.Source.add_unix_fd.html) and sets the ready time to the original monotonic deadline.
On each dispatch, `resume()` removes the old watch and checks the deadline before polling again.

The source owns the `request` through its callback data.
Returning `G_SOURCE_REMOVE` releases that state through the destroy notifier.
The caller owns the `outcome` so it can read the answer or rethrow the saved exception after the loop returns.

In an existing application, attach the source to the application's `GMainContext` and deliver completion there instead of quitting the loop.
Keep any borrowed application state alive until the source is removed. To abandon a pending request, destroy the source on the loop thread before releasing that state.

## libevent

The [libevent project](../integration/libevent/CMakeLists.txt) requires POSIX, libevent 2.1 or newer and pkg-config. It links only the core libevent library.

```sh
cmake -S integration/libevent -B build/libevent \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/libevent
cmake -DEXAMPLE="$PWD/build/libevent/libevent_example" -P test/run_example.cmake
```

[Each wait](../integration/libevent/wait.hpp) registers a [one-shot event](https://libevent.org/libevent-book/Ref4_event.html) for the current socket and directions.
Without `EV_PERSIST`, libevent stops watching before the callback runs.
[`request::advance()`](../integration/libevent/main.cpp) frees the event, checks the deadline and polls again.
If either attempt needs I/O, `request::watch()` registers a fresh event with the same callback, even if the socket and flags are unchanged.

`run()` sets one absolute deadline on the steady clock before starting the connection.
For each wait, `socket_wait::timeout()` rounds the remaining time up to microseconds and converts it to the relative `timeval` that `event_add()` expects.
The callback checks that deadline even on socket readiness because readiness and expiry can coincide.

The example uses a private `event_base`. Once the request stops scheduling waits, `event_base_dispatch()` returns and `run()` can read the answer or rethrow the saved exception.
In a shared loop, deliver completion from the callback and keep the request at a stable address until completion or abandonment.
Free the event before releasing either attempt. Only libpq closes the socket.

## libuv

The [libuv project](../integration/libuv/CMakeLists.txt) requires libuv 1.40 or newer and pkg-config.

```sh
cmake -S integration/libuv -B build/libuv \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/libuv
cmake -DEXAMPLE="$PWD/build/libuv/libuv_example" -P test/run_example.cmake
```

In [main.cpp](../integration/libuv/main.cpp), `request::run()` creates a private loop, starts the timer and submits the connection attempt.
`advance()` runs immediately and again on socket readiness or timeout. It stops the old watch before polling can change the socket. Once connected, it polls the query and registers the next watch only if the result is pending.
The [wait helpers](../integration/libuv/wait.hpp) refresh libuv's cached loop time before checking the deadline.

Closing a [poll handle](https://docs.libuv.org/en/v1.x/poll.html) stops polling immediately. Free its storage only in the close callback.
On failure, the request saves the exception, stops polling and releases any pending attempt. After `uv_run()` drains the close callbacks, `run()` closes its loop and rethrows the exception.

In an existing application, let the loop owner run and close the loop. Keep the request alive through cleanup and report errors without throwing through C callbacks.

### libuv task example

The [task project](../integration/libuv_task/CMakeLists.txt) also requires libuv 1.40 or newer and pkg-config.

```sh
cmake -S integration/libuv_task -B build/libuv_task \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/libuv_task
cmake -DEXAMPLE="$PWD/build/libuv_task/libuv_task" -P test/run_example.cmake
```

Compare [`query()` in the libuv example](../integration/libuv_task/main.cpp) with [the same coroutine in Boost.Asio](../integration/boost_asio_task/main.cpp).
Both await connection setup and the query in a `tao::pq::task<int>`. You can add another statement to `query()` without changing the libuv callbacks.

The [libuv driver](../integration/libuv_task/request.hpp) owns the task in `run()`. It calls `advance()` immediately and again on socket readiness or timeout.
Each call stops the old watch before polling can change the socket. If the task is pending, the driver watches its current `interest()` and arms the timer for the remaining time.

The driver and `query()` check the same deadline. A single poll can start both operations before libuv gets to run the timer.
On timeout, `run()` drains the close callbacks and closes the loop before propagating the exception. [Abandoning the task](Event-Loop.md#task-deadlines-and-abandonment) can close the connection.

## Qt

The [Qt project](../integration/qt/CMakeLists.txt) requires Qt 6.1 or newer with Qt Core and its meta-object compiler.
It runs without a display server. Only `qt_example` enables `AUTOMOC` for the [`Query` class](../integration/qt/query.hpp).
If CMake cannot find Qt, add its installation prefix to the same list, for example `-DCMAKE_PREFIX_PATH="$HOME/.local;/path/to/Qt"`.

```sh
cmake -S integration/qt -B build/qt -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/qt
cmake -DEXAMPLE="$PWD/build/qt/qt_example" -P test/run_example.cmake
```

[main.cpp](../integration/qt/main.cpp) connects the completion signals before scheduling `start()` on the event loop.
Even an immediate connection error can then exit the application.
In a GUI application, give `Query` a parent on the event-loop thread and connect its signals to your own slots. Use the existing application and event loop.

[query.cpp](../integration/qt/query.cpp) uses separate [socket notifiers](https://doc.qt.io/qt-6/qsocketnotifier.html) for reading and writing.
Either activation calls `advance()`, which disables both notifiers before polling.
`connectDatabase()` releases the connection attempt once connected and starts the query.
`readResult()` polls the query attempt and arms the requested notifiers while the response is pending.
`QTimer` wakes the loop on expiry. `QDeadlineTimer` checks the same time budget during local work.

**Reusing a query.** Call `start()` again on the same `Query` object, even directly from a slot connected to `finished(int)` or `failed(const QString&)`.
`reset()` stops the timer and both notifiers and releases the database resources before either signal is emitted.
Each run opens a new connection and starts a fresh deadline. Calling `start()` while a run is active has no effect.
An immediate startup error can emit `failed()` before `start()` returns, so avoid unconditional retries in a failure slot.

## Handling failures

All examples report errors on standard error and exit unsuccessfully.
For a PostgreSQL error, they include the [SQLSTATE](Error-Handling.md#sqlstate) when available.
If you keep a connection for reuse, a complete SQL error response leaves the protocol synchronized. Roll back a failed transaction or savepoint before continuing.
A [transport failure](Error-Handling.md#transport-failures) closes the connection.

The deadline covers connection setup and execution. Both phases report `operation deadline expired`.
Checks are cooperative. They cannot interrupt a libpq call, conversion or callback already in progress.

## Adapting the examples

- [Poll each attempt](Event-Loop.md#polling-an-attempt) immediately. Refresh the socket and events after every incomplete step.
- A pending query attempt keeps its transaction and connection alive. Remove the watch before polling again or abandoning the attempt. Only libpq reads, writes or closes its socket.
- [Choose a deadline policy](Event-Loop.md#notifications-and-deadlines). On expiry the examples abandon pending attempts, closing the connection without requesting [server-side cancellation](Cancellation.md#query-cancellation). Losing a response leaves the outcome of an autocommit write uncertain.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
