# Callbacks and reentrancy

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A connection invokes user code on the calling thread. [Serialize access](Connection.md#thread-safety) even when callbacks prevent recursive calls.
For callback failure handling, see [application exceptions](Error-Handling.md#application-exceptions).

[Keep a callback](#callback-getter-ownership) · [Check reentrancy](#callback-reentrancy) · [Manage lifetimes](#lifetime-during-calls) · [Replace the poller](#customizable-poll-callback)

## Callback getter ownership

| Getter | What the caller receives | After replacement or reset |
|---|---|---|
| [`poll_callback()`](#customizable-poll-callback) on a connection or pool | A const reference to the stored `std::function` | The reference observes the new callback. Reset selects the built-in poller. |
| [`notice_handler()`](Notifications.md#server-notices-and-warnings) | A shared pointer to the registered callable | A retained snapshot keeps the original callable alive. |
| [`notification_handler()` and `notification_handler(channel)`](Notifications.md#notification-framework) | A shared pointer to the registered callable | A retained snapshot keeps the original callable alive. |
| [`log_handler()`](Logging.md#logging) on a connection or pool | A shared pointer to the installed logger | A retained snapshot keeps the original logger alive. |

The getters are `noexcept`. A shared pointer is empty when no handler or logger is installed.
The way you store the result of `poll_callback()` determines whether you borrow or copy the function.

```c++
const auto& current = connection->poll_callback();  // Borrow.
auto saved = connection->poll_callback();           // Copy.
auto notice = connection->notice_handler();         // Share.
```

Copying a `std::function` can allocate or throw. If a mutable lambda captures a counter by value, `saved` has its own copy of that counter.
Invoking a notice or notification snapshot updates the same callable state as delivery through the connection.

> [!WARNING]
> Neither copying a function nor sharing a handler extends the lifetime of objects captured by reference.
> Shared ownership does not synchronize access to mutable state.

Keep the connection or pool alive while using a polling reference. For a pooled connection, keep the checkout alive.
Replacement or reset can invalidate pointers obtained from `std::function::target<T>()`. Obtain a fresh pointer before inspecting the new target.
See [pool callback ownership](Connection-Pool.md#callback-ownership) for checkout and return.

## Callback reentrancy

While taoPQ invokes a logging, polling, notice or notification callback, a protocol operation on the **same connection** throws `std::logic_error`.
This also applies during parameter conversion for a statement or COPY write and to the connection supplied to a pool lifecycle logger.
The restriction follows the connection through its transactions, pipelines, COPY transfers and large objects.

* You can inspect status, metadata and the socket, change timeouts, replace notice or notification handlers, retrieve saved exceptions and mark a checkout for discard.
* You cannot send commands, retrieve results, finish or start a transaction, change result or pipeline modes, perform COPY or large object transfers, or process input or notifications.
  This includes `close()`, `try_get_result()`, `is_busy()`, `try_flush()`, `quote_identifier()` and `make_cancel_handle()`. You can still dispatch a previously created [cancellation handle](Cancellation.md#query-cancellation).
* Use another connection for independent database work. The guard applies even when a callback on that second connection calls back into the first.
  Pool initialization can still run SQL on the new connection. Follow the [pool callback ownership rules](Connection-Pool.md#callback-ownership).

A rejected operation sends no command. The [callback's exception policy](Error-Handling.md) still applies.
For example, calling `tr->rollback()` inside `send_query.before` throws before rollback can run. If the logger lets the exception escape, taoPQ suppresses it and submits the statement in the original transaction.

These checks do not synchronize threads. Direct calls through [the native pointer](Session.md#underlying-connection-pointer) bypass them.

You must not install, replace or reset the [connection logger](Logging.md#logging) during a call. taoPQ does not check this precondition.
You may replace the [pool logger](Connection-Pool.md#pool-wide-logging) from a callback.

## Lifetime during calls

You must keep connections, transactions, pipelines, COPY readers and writers, and large objects alive until each call on them returns or unwinds.
This includes callbacks, parameter conversions and operations through another object, such as calling `connection->pipeline_sync()` on a managed pipeline.
Destroying an object during a call on it can cause undefined behavior.

You may release a shared pointer if another owner keeps the object alive. For example, if a notification handler can erase a connection from a registry of shared pointers, copy the pointer before dispatch.

```c++
const auto listener = connections.at( id );
listener->read_and_dispatch_notifications();
```

During a callback, do not release the last owner of a separate active object on the same connection. If its destructor would have to roll back, exit pipeline mode or finish COPY, taoPQ closes the connection.

Keep [borrowed statement data](Statement.md#statement-types) and [input parameter lists](Statement.md#dynamic-parameters) alive and unchanged, including during callbacks.
Move, replace or destroy an [attempt](Event-Loop.md#attempt-lifetime) only between calls, after any callbacks have returned.
Move or replace a [nonblocking COPY handle](Nonblocking-COPY.md#copy-ownership-and-recovery) only between calls, after any callbacks and conversions of borrowed rows or fields have returned.

## Customizable `poll()`-callback

```c++
// tao::pq::poll
using callback = status( const int socket,
                         const bool wait_for_write,
                         const int timeout_ms );
```

`poll::callback` is `poll::status(int socket, bool wait_for_write, int timeout_ms)`. Wait for input and, when requested, writable space.
Return `poll::status::readable` for input or `poll::status::writable` for output. Use `timeout` for an expired wait and `again` for an interruption. The descriptor is borrowed. Never close it.

The default implementation uses `poll()` or `WSAPoll()`, depending on your system.
This callback can be customized to support other I/O frameworks, e.g. Boost.Asio.

The callback receives `-1` for unlimited waiting and `0` for a nonblocking check.
taoPQ rounds positive remaining durations up to whole milliseconds and caps each polling interval at `INT_MAX` milliseconds.
If a capped interval returns `poll::status::timeout` while time remains, taoPQ polls again. Each attempt produces its own `poll.before` and `poll.result` events.
Otherwise, returning `poll::status::timeout` ends the wait, including when a custom callback reports a timeout during an unlimited wait.
Return `poll::status::again` to retry an interrupted poll.
If the callback returns an unknown `poll::status`, taoPQ throws `std::invalid_argument` and skips the `poll.result` log event.
The same recovery rules apply as when the callback throws. For example, after an interrupted `get_result()` on a manually sent query, you can reset the callback and call `get_result()` again on the same transaction.

`poll_callback()` returns a const reference to the polling callback. [Copy the function](#callback-getter-ownership) to keep the current callback after replacement, reset or destruction of the connection.

```c++
[[nodiscard]] auto poll_callback() const noexcept
   -> const std::function< poll::callback >&;
```

Use `set_poll_callback()` to replace the callback.

```c++
void set_poll_callback( std::function< poll::callback > poll_cb );
void reset_poll_callback();
```

An empty `std::function` restores the built-in poller. These calls are equivalent, including on a connection borrowed from a pool with a custom default.

```c++
connection->reset_poll_callback();
connection->set_poll_callback( {} );
connection->set_poll_callback( nullptr );
```

The connection stores the supplied function by value and calls the same object on each poll, preserving mutable state.
While taoPQ is calling it, any attempt to replace or reset it on that connection throws `std::logic_error` without changing the registration. This includes passing an empty callback.
Replacement is allowed again after the callback returns or throws. Changes on a borrowed connection leave the [pool default](Connection-Pool.md#customizable-poll-callback) unchanged.
Calling a function borrowed from `poll_callback()` yourself bypasses taoPQ's invocation guards. Keep the connection alive and the registration unchanged during that call or invoke a copy.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
