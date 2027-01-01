# Task groups for callback frameworks

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A task group runs [taoPQ coroutines](Event-Loop.md#composing-attempts-with-coroutines) on an existing GLib, libevent, libuv or Qt loop.
The group owns outstanding work, watches the current socket and schedules another turn for each [yield](Event-Loop.md#yielding-to-the-event-loop).
For Boost.Asio or standalone Asio, [await the task directly](Integrations.md#awaiting-tasks-in-asio).

**Experimental.** The headers and interfaces on this page can change in any release. The [compatibility guarantees](Development.md#compatibility) still cover `task<T>`.

[Choose a framework](#choose-a-framework) · [Submit a task](#submit-a-task) · [Share error handling](#share-error-handling) · [Deadlines](#deadlines) · [Abandonment and shutdown](#abandonment-and-shutdown)

## Choose a framework

Include the header for your loop and link the corresponding framework in your application.
Each framework header includes `<tao/pq/task.hpp>` and the shared `<tao/pq/experimental/task_group.hpp>`.
The examples link against an installed taoPQ and need only their own framework.

| Header under `tao/pq/experimental/` | Constructor in `tao::pq` | Example |
|---|---|---|
| `glib.hpp` | `glib::task_group(GMainContext*)` | [GLib 2.36+, Unix](../integration/glib_group/main.cpp) |
| `libevent.hpp` | `libevent::task_group(event_base*)` | [libevent 2.1+, POSIX](../integration/libevent_group/main.cpp) |
| `libuv.hpp` | `libuv::task_group(uv_loop_t*)` | [libuv 1.40+](../integration/libuv_group/main.cpp) |
| `qt.hpp` | `qt::task_group(QObject*)` | [Qt Core 6.1+](../integration/qt_group/main.cpp) |

For example, use a libuv loop to run a task returning an integer.

```c++
#include <tao/pq/experimental/libuv.hpp>

// Keep tasks in the application object that owns this work.
tao::pq::libuv::task_group tasks( loop );
auto db = tao::pq::with_error_handler( tasks, report );
db.submit( query(), display );
```

Here `display(int)` receives the answer and `report(std::exception_ptr)` handles failures.
Keep the group alive after submitting. Destroying it at the end of a setup function abandons everything still pending.
Each group has an explicit constructor and cannot be copied or moved. Several groups can use the same event loop.

Construct, use and destroy groups and request handles on the loop thread. Run the loop on that thread and keep it alive through [shutdown](#abandonment-and-shutdown).
For Qt, use a live context object on that thread and keep its thread affinity unchanged.

### Build an example

Follow the [framework setup](Integrations.md#build-and-run), including the dedicated test database.
Install pkg-config for GLib, libevent or libuv. From the repository root, set `name` to `glib_group`, `libevent_group`, `libuv_group` or `qt_group`.

```sh
name=libuv_group
cmake -S "integration/$name" -B "build/$name" \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build "build/$name"
cmake -DEXAMPLE="$PWD/build/$name/$name" -P test/run_example.cmake
```

Each program connects, binds two integers and prints `42`. The [GLib example](../integration/glib_group/main.cpp) handles both outcomes in one callback.
The other examples use a shared error handler. The Qt example needs no application-defined signals or meta-object compiler.

## Submit a task

Use `tasks.submit(op, callback)` or `tasks.submit(op, deadline, callback)` for a single callback that receives `std::expected<T, std::exception_ptr>`.
For separate success and error callbacks, use [`with_error_handler()`](#share-error-handling).

```c++
auto request = tasks.submit( query(), []( auto result ) {
   if( result ) {
      display( *result );
   }
   else {
      report( result.error() );
   }
} );
```

Pass a fresh task or transfer a named task with `std::move(op)`.
If it already requested I/O, [wait for readiness](Event-Loop.md#attempt-lifetime) and remove its old registration first.
The same rule applies to pending operations the task resumes.
The group takes the task and callback by value. Dropping the returned [request handle](#abandonment-and-shutdown) leaves the task running.

Submission queues the first poll, even for an immediate result. If setup throws, the exception reaches the caller of `submit()`, no callback runs and the transferred task is destroyed.
This can abandon a pending operation already owned by the task.
For each accepted submission, keep dispatching the loop until completion or abandonment.
Multiple submissions can progress independently. Use separate connections for concurrent queries and [serialize access](Connection.md#thread-safety) to each connection.

The group releases the task and removes the request before invoking the callback once on the loop thread.
A callback can submit more work, abandon other requests or destroy the group.
An abandoned request has no completion callback.
The result holds the value on success, including move-only and non-default-constructible values.
For `task<void>`, check the success flag without dereferencing.
Task, result extraction and asynchronous driver failures preserve their exceptions in `result.error()`.

The callback is invoked as an lvalue with an rvalue result. Accept `auto&&` to avoid moving the result into a by-value parameter.
An exception escaping raw callback invocation, including parameter construction, calls `std::terminate()`.
Keep all [borrowed data](Event-Loop.md#task-results-and-lifetime) alive throughout use, including callback execution and destruction.

<details>
<summary>Declarations for task_group::submit()</summary>

`group_clock` denotes `std::chrono::steady_clock`. The result type must be valid in `std::expected<T, std::exception_ptr>`.

```c++
template< typename T, typename Callback >
   requires std::invocable< Callback&,
                            std::expected< T, std::exception_ptr > >
auto submit( task< T > op, Callback callback ) -> request_handle;

template< typename T, typename Callback >
   requires std::invocable< Callback&,
                            std::expected< T, std::exception_ptr > >
auto submit( task< T > op, group_clock::time_point deadline,
             Callback callback ) -> request_handle;
```

</details>

## Share error handling

`with_error_handler(tasks, report)` returns an adapter that borrows the group.
Call `submit()` with a success callback taking the value or, for `task<void>`, no arguments.
You can omit the success callback for `task<void>`. The same [deadlines](#deadlines) and [request handles](#abandonment-and-shutdown) apply.

```c++
auto db = tao::pq::with_error_handler( tasks, report );

db.submit( fetch_user( id ), display_user );
db.submit( save_user( user ), deadline, show_confirmation );
db.submit( record_login( id ) );
```

Each submission retains its own copies of the error handlers. The adapter can go out of scope while work is pending.
In an application class, keep the group as a member and create the adapter when submitting.

```c++
auto db()
{
   return tao::pq::with_error_handler(
      tasks, [ this ]( auto error ) { report( error ); } );
}

void refresh()
{
   db().submit( query(), [ this ]( int value ) { display( value ); } );
}
```

Keep the application object alive through any callbacks using `this`.
The success callback can be move-only. Calling the adapter after its group is destroyed is invalid.

By default, `report` receives the original exception from either the operation or the invocation of its success callback.
Use `on_completion_error()` to return a second adapter with a separate handler for exceptions during success callback invocation, including argument construction.

```c++
auto orders = db.on_completion_error( report_display_error );
orders.submit( insert_order(), display_confirmation );
```

A failure in `display_confirmation` can follow a successful insert. Even an operation failure can leave a [write outcome uncertain](Event-Loop.md#task-deadlines-and-abandonment).
Do not infer that a retry is safe from either failure.
Error handlers receive `std::exception_ptr`. Keep their captures valid even if the success callback destroys the group before throwing.
An exception escaping an error handler calls `std::terminate()`. Synchronous submission failures still propagate to the caller.

<details>
<summary>Declarations for with_error_handler() and the returned adapter</summary>

```c++
template< typename Group, typename Error >
   requires std::copy_constructible< Error > &&
            std::invocable< Error&, std::exception_ptr >
[[nodiscard]] auto with_error_handler( Group& group, Error error );
```

The returned adapter has these members. The internal `task_success` constraint checks that the success callback is invocable as an lvalue with an rvalue of type `T`, or without arguments for `void`.

```c++
template< typename Handler >
   requires std::copy_constructible< Handler > &&
            std::invocable< Handler&, std::exception_ptr >
[[nodiscard]] auto on_completion_error( Handler handler ) const;

template< typename T, typename Success >
   requires task_success< Success, T >
auto submit( task< T > op, Success success ) const -> request_handle;

template< typename T, typename Success >
   requires task_success< Success, T >
auto submit( task< T > op, group_clock::time_point deadline,
             Success success ) const -> request_handle;

auto submit( task< void > op ) const -> request_handle;
auto submit( task< void > op, group_clock::time_point deadline ) const
   -> request_handle;
```

</details>

## Deadlines

Pass one absolute `std::chrono::steady_clock::time_point` before the callback.
Without it, the group imposes no deadline.

```c++
using namespace std::chrono_literals;
const auto end = std::chrono::steady_clock::now() + 5s;
db.submit( query(), end, display );
```

Expiry before a poll prevents that poll, including the first one.
Expiry while waiting or after an incomplete poll abandons the unfinished task and reports `tao::pq::timeout_reached` to the callback.
An early timer only rearms the wait. The driver preserves a result or exception produced by a poll that ran past the deadline.

A deadline cannot interrupt running code. A single poll can submit several statements.
[Check the deadline inside the coroutine](Event-Loop.md#notifications-and-deadlines) before starting each operation if submission time matters.

## Abandonment and shutdown

```c++
// task_group
[[nodiscard]] auto empty() const noexcept -> bool;
void abandon() noexcept;

// tao::pq::request_handle
request_handle() noexcept;
[[nodiscard]] auto done() const noexcept -> bool;
void abandon() const noexcept;
```

A handle is copyable and does not own the request. Its `done()` returns true for an empty handle and after completion or abandonment, even after group destruction.
`request.abandon()` suppresses delivery of a pending result. Repeated calls have no effect.
`tasks.abandon()` abandons all current requests and leaves the group reusable.
Group destruction has the same effect on pending requests.

> [!WARNING]
> Abandonment can close a connection. It does not request [PostgreSQL cancellation](Cancellation.md#query-cancellation) or establish whether a submitted statement took effect.

Abandonment removes socket watches before releasing the task. It cannot interrupt an active poll or callback.
If a nested event loop abandons a request during polling, the poll finishes with the task still alive. The driver suppresses delivery and does not schedule another poll.
Keep anything borrowed by running code alive until it returns, including members of a window that opens a modal dialog.

To finish outstanding work, stop submitting and keep running the loop until `tasks.empty()` returns true.
This means the group has no pending requests. A callback or abandoned poll can still be on the stack, and native cleanup can remain.

- **libuv** — Run the loop through pending close callbacks before `uv_loop_close()`. Even a failed submission can initiate a close. The [example](../integration/libuv_group/main.cpp) uses a private loop for this purpose.
- **Qt** — Destroying the context abandons the group's pending work. A later submission throws `std::logic_error`. Let Qt process deferred deletions after callbacks. If you drive Qt manually, include `QEvent::DeferredDelete` events.
- **GLib and libevent** — Destroy the group before releasing its main context or event base.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
