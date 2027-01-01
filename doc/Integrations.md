# Framework integrations

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

To await a taoPQ task directly in Boost.Asio or standalone Asio, see [experimental Asio support](#awaiting-tasks-in-asio).

Choose the example that matches your application's event loop. The examples in the table connect to PostgreSQL, bind `19` and `23` to `SELECT $1::integer + $2` and print `42`.
Each uses a single ten-second deadline for connection setup and the query.

Choose **individual attempts** to see how the event loop moves from connecting to executing a statement.
Choose **coroutine tasks** to keep that sequence in a portable [`task<int>`](Event-Loop.md#composing-attempts-with-coroutines).
The [task drivers support explicit yields](#driving-a-task) for longer operations.
For a longer transfer, see [COPY batches in Boost.Asio](#copy-batches-in-boostasio).

| Framework | Individual attempts | Coroutine tasks | Socket readiness | Deadline |
|---|---|---|---|---|
| Boost.Asio | [Explicit polling](#boostasio) | [Direct await (experimental)](#boostasio-task-example) | `stream_descriptor` | `steady_timer` |
| GLib | [Custom source](#glib) | [Task source](#glib-task-example) | Unix descriptor on a `GSource` | Source ready time |
| libevent | [One-shot callbacks](#libevent) | [Task callbacks](#libevent-task-example) | `EV_READ` and `EV_WRITE` | Event timeout |
| libuv | [C callbacks](#libuv) | [Task callbacks](#libuv-task-example) | `uv_poll_t` | `uv_timer_t` |
| Qt | [Reusable query](#qt) | [One request per task](#qt-task-example) | `QSocketNotifier` | `QTimer` |
| [Qt (single file)](#single-file-qt-examples) | [`SumQuery`](../integration/qt_clean/main.cpp) | [`TaskRunner`](../integration/qt_task_clean/main.cpp) | `QSocketNotifier` | `QTimer` |

Poll each attempt or task immediately and wait on its current socket interest whenever it needs I/O.
The Boost.Asio task adapter handles polling and socket waits for you.

| Event loop | Attempt driver | Task driver | Completion and errors |
|---|---|---|---|
| Boost.Asio `io_context` | [`complete()`](../integration/boost_asio/main.cpp) | [`run()`](../integration/boost_asio_task/main.cpp) | `future::get()` returns or rethrows |
| GLib main context | [`request::advance()`](../integration/glib/main.cpp) | [`request::advance()`](../integration/glib_task/request.hpp) | Read the answer or rethrow after source removal |
| libevent `event_base` | [`request::advance()`](../integration/libevent/main.cpp) | [`request::advance()`](../integration/libevent_task/request.hpp) | `run()` returns or rethrows after dispatch |
| libuv `uv_loop_t` | [`request::advance()`](../integration/libuv/main.cpp) | [`request::advance()`](../integration/libuv_task/request.hpp) | `run()` returns or rethrows after close callbacks |
| Qt `QCoreApplication` | [`Query::advance()`](../integration/qt/query.cpp) | [`Request::advance()`](../integration/qt_task/request.cpp) | `finished` or `failed` signal |

## Build and run

Each directory is a standalone CMake project. Copy just the one you need.
[Install taoPQ](Installation.md#installing-from-source) and the development files listed for your framework.
The framework dependencies are optional. Linux CI checks both a successful query and rejection of an invalid connection option for each example.

The commands below use a POSIX shell in the taoPQ checkout root. Replace `$HOME/.local` with your installation prefix.
Set [`TAOPQ_TEST_CONNECTION_STRING`](Getting-Started.md#build-and-run) for a dedicated test database.
The [launcher](../test/run_example.cmake) checks that setting and passes it to the example.
When running an executable directly, set `TAOPQ_CONNECTION_STRING` or use libpq's defaults.

## Driving a task

The `query()` coroutine can usually submit the statement in the same poll that finishes connecting.
The [single-file Qt task example](#single-file-qt-examples) yields between those steps to demonstrate how to resume without a socket wait.
For a longer transfer, you can [yield between batches of COPY rows](Event-Loop.md#yielding-to-the-event-loop) without changing the driver.
Both Asio adapters and the callback examples queue another turn when the task yields, including inside a nested task.

If you write your own driver, choose how it handles `co_await tao::pq::yield()`.
The following sketches use a named `task<int>` called `op`. Remove any old socket watch and check the [original deadline](#handling-failures) before polling.

With `poll()`, each incomplete call needs a socket wait. This is the simplest driver if you want to run through yields inline.

```c++
if( const auto answer = op.poll() ) {
   finish( *answer );
}
else {
   watch( op.interest() );
}
```

Pass `tao::pq::stop_on_yield` to `poll()` to distinguish a yield from a socket wait.
Have `schedule()` queue one more call to the driver and return to the event loop. Waiting for socket readiness here could stall work already buffered in libpq.

```c++
const auto step = op.poll( tao::pq::stop_on_yield );
if( step.completed() ) {
   finish( step.value() );
}
else if( step.yielded() ) {
   schedule();
}
else {
   watch( op.interest() );
}
```

Keep the task and callback data alive until the continuation runs or is removed.
Yielding gives other handlers a chance to run. The event loop decides which handler runs next.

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

Await a temporary with `co_await make_task()`. For a named task, use `co_await std::move( op )`.
If the task's last poll requested I/O, [wait for a requested socket event](Event-Loop.md#polling-an-attempt) and remove any existing registration before awaiting the task.
A fresh task or one suspended at [`yield()`](Event-Loop.md#yielding-to-the-event-loop) needs no socket wait of its own.
The same [readiness rule](Event-Loop.md#awaiting-operations) still applies to any pending operation the task resumes, such as a borrowed COPY write.

The adapter takes ownership of the task when Asio initiates the operation. [Pre-existing cancellation](#cancellation-and-failure) can prevent that transfer.
The result is `T`, including `void`. Both move-only types and non-default-constructible types such as [`result`](Result.md) work.
Exceptions from the task or result extraction propagate at the await expression.
Await individual attempts inside a taoPQ task. Direct awaiting in Asio applies only to tasks. The task's call operator is an implementation detail for Asio. Other completion tokens are unsupported.

Both adapters post the first poll to the coroutine's executor, even for an immediately ready task.
When a task needs I/O, the adapter waits for either requested socket event. It releases the borrowed descriptor before polling again.
At [`co_await tao::pq::yield()`](Event-Loop.md#yielding-to-the-event-loop) inside a taoPQ task, the adapter posts another poll to the same executor without a socket wait.
This also works in nested taoPQ tasks. They share the driver and need no additional `co_spawn()`.
The first socket wait allocates descriptor storage that the operation reuses. A result with a potentially throwing move needs separate storage for delivery. Asio can also allocate memory.
Keep [borrowed data](Event-Loop.md#task-results-and-lifetime) alive and serialize access, including cancellation, on the event-loop thread or a strand.

### Cancellation and failure

By default, if the coroutine is already cancelled, Asio throws a system error with code `operation_aborted` before the adapter can move or poll the task.
With `co_await std::move( op )`, you still own `op` if it remains in scope. With `co_await make_task()`, the temporary is destroyed during unwinding.
Even an unpolled task can own a [pending query passed as an argument](Event-Loop.md#awaiting-operations). Destroying that task abandons the query and closes the connection.

To allow an already cancelled coroutine to start a task, use `co_await boost::asio::this_coro::throw_if_cancelled( false )` or `co_await asio::this_coro::throw_if_cancelled( false )`.
This leaves the coroutine's cancellation state intact. The driver receives new terminal cancellation requests, but Asio does not replay the earlier request.
The setting also affects later awaits. Pass `true` to restore the default check.

After ownership transfers, the driver checks for terminal Asio cancellation before each poll and before posting a continuation or starting a socket wait.
Cancellation while a poll is queued takes effect before the task resumes. Cancellation at a check or during a wait abandons the task and reports Asio's `operation_aborted`.
The error code alone does not tell you whether ownership transferred.
Cancellation and other descriptor errors throw `boost::system::system_error` in Boost.Asio or `std::system_error` in standalone Asio.

The application controls deadlines. Cancellation cannot interrupt a running poll or [cancel a PostgreSQL command](Cancellation.md#choosing-a-cancellation-strategy). A completed operation can win a race with cancellation.

Exceptions from initiating Asio operations, such as allocation failure, can escape the event loop.
If starting simultaneous read and write waits throws, the adapter releases the socket registration and ignores late completions.
Keep borrowed data alive until the context runs or destroys the remaining handlers. They can still own the task.

Destroying the context with a poll queued or a wait outstanding abandons the task without resuming the caller.
The adapter releases any socket registration and destroys the task before the awaiting coroutine's locals are destroyed.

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

### COPY batches in Boost.Asio

The [batch project](../integration/boost_asio_batch/CMakeLists.txt) uses the same experimental adapter on POSIX with Boost 1.85 or newer.
It reads 1,000 integers with COPY and prints their sum, `500500`.

```sh
cmake -S integration/boost_asio_batch -B build/boost_asio_batch \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/boost_asio_batch
cmake -DEXAMPLE="$PWD/build/boost_asio_batch/boost_asio_batch" \
  -P test/run_example.cmake
```

In [main.cpp](../integration/boost_asio_batch/main.cpp), `start_copy()` connects and returns a ready reader that keeps the connection alive.
The outer Boost.Asio coroutine owns the reader and total. Each [`read_batch()`](Nonblocking-COPY.md#reading-copy-in-batch-tasks) task borrows both for up to 256 rows.

<!-- source: integration/boost_asio_batch/main.cpp -->
```c++
auto sum_rows( std::string info, const clock_type::time_point deadline )
   -> asio::awaitable< int >
{
   auto reader = co_await start_copy( std::move( info ), deadline );
   int total = 0;
   // Asio posts the first poll of each new task to the executor.
   do {
      check_deadline( deadline );
   } while( co_await read_batch( reader, total ) );
   co_return total;
}
```

Each direct await gives queued handlers a chance to run, even when the next rows are already buffered.
To keep the reader and total inside one taoPQ task, [yield explicitly between batches](Event-Loop.md#yielding-to-the-event-loop).
The row limit bounds work between batches. A single slow row can still delay a timer.

The example runs a private `io_context` until completion or a ten-second deadline. On timeout, destroying the context abandons pending work.
In a shared event loop, use a per-request timer as in the [query example](#boostasio-task-example).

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

### GLib task example

The [task project](../integration/glib_task/CMakeLists.txt) requires Unix, GLib 2.36 or newer and pkg-config.

```sh
cmake -S integration/glib_task -B build/glib_task \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/glib_task
cmake -DEXAMPLE="$PWD/build/glib_task/glib_task" -P test/run_example.cmake
```

In [main.cpp](../integration/glib_task/main.cpp), `query()` awaits the connection and the statement. Pass the fresh task and its deadline to [`run()`](../integration/glib_task/request.hpp).
The local `request` owns the task. One source borrows the request while `run()` iterates a private `GMainContext` until the source removes itself.
An iteration can wake without dispatching the source.

The first dispatch polls immediately. If you transfer a task that already requested I/O,
[wait for readiness](Event-Loop.md#attempt-lifetime) and remove its watch before calling `run()`.
Later dispatches remove any old descriptor before polling again.
On a [yield](#driving-a-task), `advance()` sets the same source's ready time to zero so GLib can dispatch it again without a descriptor.
When the task needs I/O, `advance()` registers its current socket and sets the ready time to the original deadline.
The example's `clock_type` uses GLib's monotonic clock in microseconds. The source and the checks in `advance()` and `query()` all use the same absolute time.

In a shared main context, let the application drive the loop and deliver completion from the callback.
Keep the request at a stable address until the source is removed and any active callback has returned.
To abandon the task, call [`g_source_destroy()`](https://docs.gtk.org/glib/method.Source.destroy.html) on the loop thread before releasing the request.
Dropping your source reference alone leaves the context's reference intact.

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
On socket readiness, [`request::advance()`](../integration/libevent/main.cpp) frees the event, checks the deadline and polls again.
If either attempt needs I/O, `request::watch()` registers a fresh event with the same callback, even if the socket and flags are unchanged.

`run()` sets one absolute deadline on the steady clock before starting the connection.
For each wait, `socket_wait::arm()` rounds the remaining time up to microseconds and converts it to the relative `timeval` that `event_add()` expects.
The callback checks that deadline even on socket readiness because readiness and expiry can coincide.
Libevent [caches the time](https://libevent.org/libevent-book/Ref3_eventloop.html) while running callbacks, so a socket timeout can arrive before the steady-clock deadline.
If the callback receives only `EV_TIMEOUT` and time remains, it rearms the same event without polling.

The example uses a private `event_base`. Once the request stops scheduling waits, `event_base_dispatch()` returns and `run()` can read the answer or rethrow the saved exception.
In a shared loop, deliver completion from the callback and keep the request at a stable address until completion or abandonment.
Free the event before releasing either attempt. Only libpq closes the socket.

### libevent task example

The [task project](../integration/libevent_task/CMakeLists.txt) requires POSIX, libevent 2.1 or newer and pkg-config.

```sh
cmake -S integration/libevent_task -B build/libevent_task \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/libevent_task
cmake -DEXAMPLE="$PWD/build/libevent_task/libevent_task" \
  -P test/run_example.cmake
```

In [main.cpp](../integration/libevent_task/main.cpp), `query()` awaits both database operations.
The [request](../integration/libevent_task/request.hpp) owns the task. `run()` polls it before entering the private event loop.
If the task already requested I/O, [wait for readiness](Event-Loop.md#attempt-lifetime) and remove its watch before calling `run()`.
On a [yield](#driving-a-task), `advance()` schedules a one-shot timer with a zero timeout and no socket to resume the task.
For I/O it arms a one-shot event for the current socket with the time left until the original deadline.
As in the [attempt example](#libevent), an early socket timeout rearms the event without polling.

The callback frees the old event before polling again. On completion or failure it schedules no further event, so dispatch returns and `run()` returns the answer or rethrows.
In a shared loop, keep the request at a stable address while its event is pending or its callback is running.
Destroying the request frees its event before abandoning the task.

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

The [request](../integration/libuv_task/request.hpp) owns the task. `run()` starts the request and polls the task before entering the private loop.
If the task already requested I/O, [wait for readiness](Event-Loop.md#attempt-lifetime) and remove its watch before calling `run()`.
For I/O, `advance()` watches the task's current `interest()`. On readiness it closes the old watch before polling can change the socket.

One timer covers all socket waits and yields. The driver checks the same steady-clock deadline before and after each poll.
The [libuv timer](https://docs.libuv.org/en/v1.x/timer.html) uses the loop's cached time in milliseconds and can fire early.
If time remains, the callback rearms only the timer. It leaves the task suspended and its socket watch or continuation in place.
`query()` also checks the deadline before starting each operation because one poll can start both before the timer runs.

On the first [yield](#driving-a-task), the driver initializes a reusable `uv_idle_t` handle.
This avoids a [busy loop with zero-timeout timers in libuv versions before 1.48](https://github.com/libuv/libuv/releases/tag/v1.48.0).
The idle callback stops the handle before polling again. Leaving it active during a socket wait would keep the loop busy.

On completion or failure, the request closes every initialized handle. `run()` drains the close callbacks and closes the loop before returning or rethrowing.
In a shared loop, call `finish()` to abandon a suspended request and keep it at a stable address until all close callbacks have run.
Releasing the request [abandons any pending task](Event-Loop.md#task-deadlines-and-abandonment) and can close the connection.

## Qt

The [Qt project](../integration/qt/CMakeLists.txt) requires Qt 6.1 or newer with Qt Core and its meta-object compiler.
It runs without a display server. The `qt_example` target enables `AUTOMOC` for the [`Query` class](../integration/qt/query.hpp).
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

### Qt task example

The [task project](../integration/qt_task/CMakeLists.txt) requires Qt 6.1 or newer with Qt Core and its meta-object compiler.

```sh
cmake -S integration/qt_task -B build/qt_task \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/qt_task
cmake -DEXAMPLE="$PWD/build/qt_task/qt_task" -P test/run_example.cmake
```

In [main.cpp](../integration/qt_task/main.cpp), create one [`Request`](../integration/qt_task/request.hpp) for each `query()` task.
The constructor schedules the first poll for the event loop, giving you time to connect `finished(int)` and `failed(const QString&)` even for immediate completion.

[`Request::advance()`](../integration/qt_task/request.cpp) stops the timer and disables both socket notifiers before polling.
This prevents a timeout from reentering `advance()` if the task opens a nested event loop, for example through a modal dialog.
A poll can also close or replace the socket.
`pollTask()` checks the same steady-clock deadline as `query()` before and after each poll.
On a [yield](#driving-a-task), `QTimer::singleShot( 0, this, &Request::advance )` queues another turn. Binding the callback to the request prevents it from running after the request is destroyed.
If the task needs I/O, `waitForSocket()` enables the requested directions on the current socket and starts the timer for the remaining time.
On completion or failure, `advance()` releases the task before a connected slot can run.

In a GUI application, give the request a parent on the event-loop thread.
Between polls, destroying the request stops its notifiers and [abandons the task](Event-Loop.md#task-deadlines-and-abandonment) without emitting a completion signal.

> [!WARNING]
> Keep `Request` or [`TaskRunner`](#single-file-qt-examples) and its parent alive [throughout each poll](Event-Loop.md#attempt-lifetime).
> If a task opens a nested event loop, a callback in that loop must defer destruction until `poll()` returns.
> Stopping the timer and socket notifiers prevents another poll, but the current one still uses the task.

### Single-file Qt examples

Each project puts the driver and its caller in one source file.
Call [`SumQuery::start(info)`](../integration/qt_clean/main.cpp) to add `19` and `23`, or pass both operands with `start(info, a, b)`.
It ignores overlapping starts. You can restart from either completion slot.
An immediate error can emit `failed()` before `start()` returns, so avoid unconditional retries.

In [`TaskRunner`](../integration/qt_task_clean/main.cpp), `query()` explicitly yields after connecting.
The driver queues the next poll without waiting for socket activity.

With Qt 6.1 or newer, Qt Core and its meta-object compiler, build both projects from the checkout root.
Each should print `42` and exit successfully.

```sh
for target in qt_clean qt_task_clean; do
   cmake -S "integration/$target" -B "build/$target" \
      -DCMAKE_PREFIX_PATH="$HOME/.local"
   cmake --build "build/$target"
   cmake -DEXAMPLE="$PWD/build/$target/$target" -P test/run_example.cmake
done
```

## Handling failures

All examples report errors on standard error and exit unsuccessfully.
For a PostgreSQL error, they include the [SQLSTATE](Error-Handling.md#sqlstate) when available.
If you keep a connection for reuse, a complete SQL error response leaves the protocol synchronized. Roll back a failed transaction or savepoint before continuing.
A [transport failure](Error-Handling.md#transport-failures) closes the connection.

The deadline covers connection setup and execution. Both phases report `operation deadline expired`.
Checks are cooperative. They cannot interrupt a libpq call, conversion or callback already in progress.

## Adapting the examples

- [Poll each attempt](Event-Loop.md#polling-an-attempt) immediately. Refresh the socket and events whenever the task or attempt needs I/O.
- A pending query attempt keeps its transaction and connection alive. Remove the watch before polling again or abandoning the attempt. Only libpq reads, writes or closes its socket.
- [Choose a deadline policy](Event-Loop.md#notifications-and-deadlines). On expiry the examples abandon pending attempts, closing the connection without requesting [server-side cancellation](Cancellation.md#query-cancellation). Losing a response leaves the outcome of an autocommit write uncertain.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
