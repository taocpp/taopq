# Query Cancellation

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Create a `tao::pq::cancel_handle` on the connection's owning thread. This prepares an independent libpq cancellation object without sending a request.

- For a pending [`execute_start()` query](#cancelling-a-pending-query), call `query.make_cancel_handle()` when cancellation is requested.
- For a blocking operation, call `connection->make_cancel_handle()` before starting. With manual I/O you can also create the handle between `send()` and `get_result()`.

[Blocking dispatch](#dispatching-a-request) · [Handle lifetime](#handle-ownership) · [Event loop](#nonblocking-query-cancellation)

## Cancelling a pending query

```c++
// query_attempt
[[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
```

While a [query attempt](Event-Loop.md#running-one-statement) is pending, create the handle outside `poll()`, even if the attempt owns the last reference to a pool checkout.
The query reserves the connection, so `connection->make_cancel_handle()` throws `std::logic_error` during this time.

```c++
// On cancellation, while query is still pending:
auto cancel = query.make_cancel_handle().cancel_start();
```

[Poll the cancellation attempt](#nonblocking-query-cancellation) on its own socket and keep polling the query.
PostgreSQL targets the command running on the backend. A handle created through a query can still affect a later command if dispatched late.
Retire unused handles and settle both operations before starting unrelated work or returning the checkout.

Creating a handle leaves the query and its socket interest unchanged, even if creation fails.
A moved-from or consumed attempt throws `std::logic_error`. The usual [callback, connection and handle lifetime rules](#handle-ownership) apply.

## Dispatching a request

```c++
// connection
[[nodiscard]] auto make_cancel_handle() -> cancel_handle;
```

```c++
// cancel_handle
void cancel();
```

The database thread uses `connection->make_cancel_handle()` to create a move-only handle. Pass it to a controller through a `std::promise< tao::pq::cancel_handle >` named `ready`.
Check [diagnostics for sensitive data](Error-Handling.md#reporting-errors) before sharing error output.

```c++
ready.set_value( connection->make_cancel_handle() );
try {
   connection->execute( "SELECT pg_sleep($1)", 30 );
}
catch( const tao::pq::query_canceled& e ) {
   std::cerr << "SQLSTATE " << e.sqlstate
             << ": " << e.what() << '\n';
}
```

The controller obtains the handle through the corresponding future. Choose either blocking dispatch or [nonblocking dispatch](#nonblocking-query-cancellation). For blocking dispatch, call `cancel()` once during the query.

> [!WARNING]
> **Coordinate the request with the query's lifetime.** Receiving the handle does not mean the query has started.
> PostgreSQL targets the command currently running on that backend. An early request can have no effect and a late request can interrupt a subsequent command.
> Retire the handle and wait for any cancellation attempt to finish before starting unrelated work or returning the checkout.

```c++
auto handle = future.get();
// On a cancellation request while the query is running:
handle.cancel();
```

The [integration test](../test/integration/cancel_handle.cpp) shows how a second connection can observe a running query.

## Handle ownership

<details class="custom-block details">
<summary>Copy, move and destruction of cancel_handle</summary>

```c++
cancel_handle( const cancel_handle& ) = delete;
cancel_handle( cancel_handle&& ) noexcept = default;
auto operator=( const cancel_handle& ) -> cancel_handle& = delete;
auto operator=( cancel_handle&& ) noexcept
   -> cancel_handle& = default;
~cancel_handle() = default;
```

</details>

* The handle is move-only. Moving transfers ownership. Destroying an unused handle or overwriting it by move assignment releases its resources without sending a request.
* Both `cancel()` and `cancel_start()` consume the handle even if dispatch fails. Calling either on a moved-from, consumed or expired handle throws `std::logic_error`.
* The handle holds a weak reference to its original connection or [pool checkout](Connection-Pool.md#ownership-and-return). Dispatch temporarily keeps that owner alive. Use only one thread at a time for each handle. The original connection still requires exclusive access by its owning thread.
* Creating a handle on a closed connection throws `tao::pq::connection_error`. Creation during a [callback on that connection](Callbacks.md#callback-reentrancy) throws `std::logic_error`. Native creation or dispatch failures throw `tao::pq::error` on the calling thread.
* `cancel()` blocks while [libpq sends the request](https://www.postgresql.org/docs/17/libpq-cancel.html). It uses the original connection's encryption requirements and runs independently of taoPQ's [operation timeout](Connection.md#timeouts), polling callback and cancellation logger.

A successful return from `cancel()` means libpq dispatched the request. The database thread must still process the original result, even if dispatch threw.
A command that already finished can succeed normally. When PostgreSQL reports cancellation, `query_attempt::poll()`, `execute()`, `get_result()` or `try_get_result()` throws `tao::pq::query_canceled`.
Other causes, such as a server-side [`statement_timeout`](Timeouts.md#errors-and-recovery), can produce the same SQLSTATE.

In an explicit transaction, roll back the failed transaction or its current savepoint before continuing.
In a [pipeline](Pipeline.md#pipeline-mode), the request can affect whichever command is running. Consume skipped results and the synchronization marker as usual.
For an active synchronous COPY transfer, use the reader's [`cancel()`](Bulk-Transfer.md#stopping-a-reader-early) or the writer's [`abort()`](Bulk-Transfer.md#aborting-copy-and-handling-errors) on the owning thread to perform protocol cleanup.
Both accept SQLSTATE `57014` as completed cleanup, even when a separate cancellation or server timeout caused it. This also applies to nonblocking [`try_abort()`](Nonblocking-COPY.md#writing-without-waiting).

## Nonblocking query cancellation

```c++
// cancel_handle
[[nodiscard]] auto cancel_start() -> cancel_attempt;

// cancel_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() -> bool;
```

<details class="custom-block details">
<summary>Copy, move and destruction of cancel_attempt</summary>

```c++
cancel_attempt( const cancel_attempt& ) = delete;
cancel_attempt( cancel_attempt&& ) noexcept = default;
auto operator=( const cancel_attempt& )
   -> cancel_attempt& = delete;
auto operator=( cancel_attempt&& other ) noexcept
   -> cancel_attempt&;
~cancel_attempt() = default;
```

</details>

Call `cancel_start()` on a fresh handle to start dispatch from an event loop.
The returned `tao::pq::cancel_attempt` owns a separate cancellation socket. [Call `poll()` immediately](Event-Loop.md#polling-an-attempt). The first call returns `false` and requests a writable socket.
After each incomplete poll, retrieve a fresh `interest()`. The descriptor can change and the direction can switch between writing and reading.
Apply the [readiness and rearming rules](Event-Loop.md#readiness-and-event-triggering) independently to the cancellation socket and the original connection.
The descriptor is borrowed. Never close it yourself, and remove any event registration before polling or abandoning the attempt.

This example takes ownership of a handle. The [example helpers](../example/attempt.hpp) check a five-second dispatch deadline before submission, before each poll and around each blocking socket wait.
In an event loop, use readiness and timer callbacks.

```c++
void request_cancel( tao::pq::cancel_handle handle )
{
   const auto deadline = PQgetCurrentTimeUSec() + 5'000'000;
   check_deadline( deadline );
   complete( handle.cancel_start(), deadline );
}
```

**A `true` result confirms dispatch only.** Always process the original query result on the database thread.
Abandoning an attempt or encountering an error cannot retract a request that has already reached the server.
Coordinate any further use of that backend with the original query's completion.

* The move-only attempt keeps the original connection or pool checkout alive while dispatch is pending. A successful or throwing `poll()` consumes the attempt and releases that reference immediately.
* Moving transfers ownership. Destruction or move assignment over a pending attempt abandons it, closes the cancellation socket and releases the checkout reference.
* Calling `poll()` or `interest()` on a moved-from or consumed attempt throws `std::logic_error`. Native failures during startup, socket lookup or polling throw `tao::pq::error`.
* You can transfer the attempt to another thread. Serialize access to it. Dispatch uses the original encryption requirements and runs independently of the connection's logger, polling callback and operation timeout.
* [libpq ignores `connect_timeout` during cancellation polling➚](https://www.postgresql.org/docs/17/libpq-cancel.html). The caller manages the deadline.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
