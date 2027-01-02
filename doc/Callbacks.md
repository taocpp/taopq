# Callbacks and reentrancy

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A connection invokes user code on the calling thread. [Serialize access across threads](Connection.md#thread-safety) even when taoPQ checks for recursive calls.

[Allowed operations](#callback-reentrancy) · [Coroutines](#callbacks-and-coroutines) · [Lifetimes](#lifetime-during-calls) · [Failures](#callback-failures) · [Keep a callback](#callback-getter-ownership) · [Replace the poller](#customizable-poll-callback)

## Callback reentrancy

While a logging, polling, notice or notification callback runs, use another connection for independent database work.
The following rules apply to the **same connection**, including its transactions, pipelines, COPY transfers and large objects.
They also apply during parameter conversion for a statement or COPY write and to the connection supplied to a pool lifecycle logger.

| Rule | Examples |
|---|---|
| Permitted | Inspect status, metadata or the socket. Change timeouts, replace notice or notification handlers, retrieve saved exceptions or mark a checkout for discard. |
| Rejected with `std::logic_error` | Send commands, retrieve results, start or finish transactions, change result or pipeline modes, transfer data through COPY or large objects, process input or dispatch notifications. |
| Caller precondition | [Keep active objects alive](#lifetime-during-calls). Leave the [connection logger](Logging.md#logging) unchanged throughout a call. Violating these rules can cause undefined behavior. |

**Why is `is_busy()` restricted?** It can process buffered input.
The guard rejects it along with `close()`, `try_get_result()`, `try_flush()`, `quote_identifier()` and `make_cancel_handle()`.
You can still dispatch a previously created [cancellation handle](Cancellation.md#query-cancellation).

The guard remains active if a callback on a second connection calls back into the first.
Direct calls through [the native pointer](Session.md#underlying-connection-pointer) bypass these checks.

Pool initialization can run SQL on the new connection. You can also replace the [pool logger](Connection-Pool.md#pool-wide-logging) from a callback.
See [pool callback ownership](Connection-Pool.md#callback-lifetimes-and-ownership).

## Callbacks and coroutines

Use synchronous functions for notice and notification handlers, logging, pool `initialize` and `on_change`, and transaction `on_retry`.
These callbacks use `std::function<void(...)>`, which can accept a callable returning [`tao::pq::task<T>`](Event-Loop.md#composing-attempts-with-coroutines) and silently discard the task.
A newly created task starts on its first poll, so the coroutine body never runs.

To schedule follow-up work, copy the data you need during the callback and queue it for your event loop.

[`retry_transaction()`](Transaction.md#callable-and-result-lifetime) rejects a work callable that directly returns a taoPQ task at compile time.
If you wrap the callable in `std::function<void(...)>` first, the helper sees only `void` and can commit without running the coroutine.

## Lifetime during calls

You must keep connections, transactions, pipelines, COPY readers and writers, and large objects alive until each call on them returns or unwinds.
This includes parameter conversions and callbacks invoked by the underlying connection.
Destroying an object during a call on it can cause undefined behavior.

You may release a shared pointer if another owner keeps the object alive. For example, if a notification handler can erase a connection from a registry of shared pointers, copy the pointer before dispatch.

```c++
const auto listener = connections.at( id );
listener->read_and_dispatch_notifications();
```

During a callback, do not release the last owner of a separate active object on the same connection. If its destructor would have to roll back, exit pipeline mode or finish COPY, taoPQ closes the connection.

Keep [borrowed statement data](Statement.md#statement-types), [input parameter lists](Statement.md#combining-input-lists) and borrowed argument buffers alive and unchanged, including during callbacks.
Move, replace or destroy an [attempt](Event-Loop.md#attempt-lifetime) only between calls, after any callbacks have returned.
Move or replace a [nonblocking COPY handle](Nonblocking-COPY.md#copy-ownership-and-recovery) only between calls, after any callbacks and conversions of [borrowed rows or fields](Bulk-Transfer.md#ownership-and-lifetimes) have returned.

Move or replace a [large object](Large-Object.md#opening-an-existing-large-object) only between calls, after any callbacks have returned.
During move assignment, this restriction applies to both the source and the destination.

## Callback failures

A rejected operation sends no command. Whether the outer call continues depends on the [callback's exception policy](Error-Handling.md#application-exceptions).
For example, calling `tr->rollback()` inside `send_query.before` throws before rollback can run. If the logger lets the exception escape, taoPQ suppresses it and submits the statement in the original transaction.

Explicit notification delivery propagates handler exceptions. During automatic delivery, retrieve the first saved failure with `take_notification_exception()`. For notices use `take_notice_exception()`.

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
Pass the snapshot directly to [`set_notice_handler()`](Notifications.md#server-notices-and-warnings) or [`set_notification_handler()`](Notifications.md#handling-messages) to reinstall the original callable. Dereferencing a nonempty snapshot and passing the function would copy it.

> [!WARNING]
> Neither copying a function nor sharing a handler extends the lifetime of objects captured by reference.
> Shared ownership does not synchronize access to mutable state.

Keep the connection or pool alive while using a polling reference. For a pooled connection, keep the checkout alive.
Replacement or reset can invalidate pointers obtained from `std::function::target<T>()`. Obtain a fresh pointer before inspecting the new target.
See [checkout settings](Connection-Pool.md#checkout-settings) for what the pool restores on return.

## Customizable `poll()`-callback

```c++
// tao::pq::poll
using callback = status(
   socket_interest interest,
   std::optional< std::chrono::milliseconds > timeout );
```

Wait for any requested event on [`interest.socket`](Event-Loop.md#socket-interest).
For synchronous operations taoPQ always sets `interest.read` and also sets `interest.write` while output needs flushing.
Return `poll::status::readable` for input or `poll::status::writable` for output. Return `poll::status::timeout` when the wait expires and `poll::status::again` to retry an interrupted poll. The descriptor is borrowed. Never close it.

The default implementation uses `poll()` or `WSAPoll()`, depending on your system.

The callback receives `std::nullopt` for unlimited waiting and a duration of zero for a nonblocking check.
taoPQ rounds positive remaining durations up to whole milliseconds and caps each polling interval at `INT_MAX` milliseconds.
If a capped interval returns `poll::status::timeout` while time remains, taoPQ polls again. Each attempt produces its own `poll.before` and `poll.result` events.
Otherwise, returning `poll::status::timeout` ends the wait, including when a custom callback reports a timeout during an unlimited wait.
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

Calling `reset_poll_callback()` or passing `{}`, `nullptr` or an empty `std::function` to `set_poll_callback()` restores the built-in poller, even on a connection borrowed from a pool with a custom default.

The connection stores the supplied function by value and calls the same object on each poll, preserving mutable state.
While taoPQ is calling it, any attempt to replace or reset it on that connection throws `std::logic_error` without changing the registration. This includes passing an empty callback.
Replacement is allowed again after the callback returns or throws. Changes on a borrowed connection leave the [pool default](Connection-Pool.md#customizable-poll-callback) unchanged.
Calling a function borrowed from `poll_callback()` yourself bypasses taoPQ's invocation guards. Keep the connection alive and the registration unchanged during that call or invoke a copy.
When called directly, the built-in poller clamps finite durations to the range from zero to `INT_MAX` milliseconds.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
