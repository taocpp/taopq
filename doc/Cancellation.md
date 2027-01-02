# Query Cancellation

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

To stop a pending [`execute_start()` query](Event-Loop.md#running-one-statement) or [query stream](Event-Loop.md#streaming-a-query), decide whether you can spend time recovering the connection.

[Run the cancellation example](../example/README.md#cancellation-and-recovery) to see a single thread cancel a slow query, roll back and reuse the same session.

[Pending query](#cancelling-a-pending-query) · [Blocking operation](#cancelling-a-blocking-operation) · [Nonblocking dispatch](#nonblocking-cancellation-dispatch) · [Handle lifetime](#handle-ownership-and-lifetime)

## Choosing a cancellation strategy

| Strategy | What to do | Connection reuse |
|---|---|---|
| [Graceful cancellation](#graceful-cancellation) | Request cancellation and keep processing the response. Allow time for cleanup. | Possible after recovery. |
| Abandonment | Remove the socket watch and destroy the pending query attempt or stream. This closes the connection without waiting or sending a cancellation request. | Obtain a new connection. |

If you lose the response to an autocommit write, either strategy can leave you unsure whether the write took effect.
Check the outcome before retrying.

## Cancelling a pending query

### Creating a cancellation handle

```c++
// query_attempt, query_stream, nonblocking_table_reader,
// nonblocking_table_writer
[[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
```

On the connection's owning thread, call `make_cancel_handle()` on the active operation between steps.

* For a [query attempt](Event-Loop.md#running-one-statement), call `query.make_cancel_handle()` between polls.
* For a [stream](Event-Loop.md#streaming-a-query), call `stream.make_cancel_handle()` between calls to `poll_next()`.
* For [nonblocking COPY](Nonblocking-COPY.md#stopping-a-transfer), use `reader.make_cancel_handle()` or `writer.make_cancel_handle()`, including during startup and while a final response is pending.

This works even if the operation owns the last reference to a pool checkout.
The operation reserves the connection, so `connection->make_cancel_handle()` throws `std::logic_error` during this time.

Creating a handle prepares an independent libpq cancellation object without sending a request.
The operation, its socket interest and any buffered COPY row stay unchanged even if creation fails.
A moved-from or completed operation throws `std::logic_error`. The usual [callback, connection and lifetime rules](#handle-ownership-and-lifetime) apply.

### Cancelling an awaited query

For graceful cancellation, prefer [polling the query directly](Event-Loop.md#running-one-statement) so the driver can obtain its cancellation handle on demand.
Inside a [task](Event-Loop.md#awaiting-operations), start a named query, give the controller `query.make_cancel_handle()`, then `co_await std::move( query )`.
The task takes ownership and exposes no cancellation handle.

Keep the checkout outside the task. To cancel a pending query, the controller calls `cancel_start()` on the retained handle.
Follow the [numbered steps below](#graceful-cancellation), polling the task in place of the query.
One poll can submit the next command before a late cancellation arrives. Start subsequent work only after [recovery](#recovering-the-connection).

### Graceful cancellation

When a user asks to stop the query or the execution deadline expires, start dispatch if the query is still pending.

```c++
auto cancel = query.make_cancel_handle().cancel_start();
```

1. [Poll the cancellation attempt](#nonblocking-cancellation-dispatch) immediately. Keep the original query's watch active.
2. Drive each pending attempt on its own socket. After each incomplete poll, register its current `interest()`.
3. Save each result or exception as it arrives. Either attempt can finish first.
4. Once both have finished, [recover the connection](#recovering-the-connection) before reusing it.

For a stream, resume `poll_next()` even if the consumer is paused. Discard unwanted chunks and keep polling until the terminal response. A chunk never completes the query.

In the [runnable example](../example/cancellation/main.cpp), `wait_until()` returns `false` if the execution deadline expires while the query is pending.
`cancel_and_drain()` drives both sockets and saves any SQL exception until dispatch finishes.
`run()` includes rollback in the five-second cleanup budget. If dispatch, draining or rollback fails, it gives up the connection.
After rollback, `verify_reuse()` checks that a new query returns `42` on the same PostgreSQL backend.
See how to [budget time for recovery](Timeouts.md#execution-and-cleanup-deadlines) and [coordinate the timers and sockets](Event-Loop.md#execution-and-cleanup-deadlines).

### Cancellation outcomes

> [!IMPORTANT]
> **Successful dispatch only confirms that libpq sent the request.** Read the original response to learn what happened to the command.

| Query | Cancellation dispatch | Next step |
|---|---|---|
| Pending | Pending | Keep polling both attempts as their sockets become ready. |
| Pending | Succeeded or failed | Keep polling the query or abandon it at the cleanup deadline. |
| Result or SQL error | Pending | Save the outcome and finish dispatch before issuing another command. |
| Success | Succeeded | Use the result. The command finished before cancellation took effect. |
| `query_canceled` | Succeeded | Recover any failed transaction or savepoint. |
| Other SQL error | Succeeded | Handle the [SQL error](Error-Handling.md#sql-errors) as usual. |
| Result or SQL error | Failed or abandoned | Preserve the query outcome. Discard the connection if a late request could affect later work. |
| Transport failure on the query connection | Any | Remove the watches, release both attempts and obtain a new connection. |

If handle creation fails, no request was sent. If dispatch fails or you abandon it, the request may already have reached PostgreSQL.
PostgreSQL targets the command running on the backend, even when you created the handle through a particular query.
Retire unused handles before starting unrelated work.

When PostgreSQL reports cancellation, `query.poll()` throws `tao::pq::query_canceled`.
SQLSTATE `57014` can also come from a server-side [`statement_timeout`](Timeouts.md#errors-and-recovery).

### Recovering the connection

Before issuing another command, including rollback, finish dispatch and process the complete query response.
If a late cancellation could still reach the backend, discard the connection.
For a [pooled connection](Error-Handling.md#returning-a-pooled-connection), keep a checkout reference until you have made that decision.

After `query_canceled`, [check that the connection is still open](Error-Handling.md#what-connection-status-tells-you).
In a pipeline, cancellation can affect whichever command is running. [Process all queued groups](Pipeline.md#cancellation-and-deadlines) before leaving pipeline mode.
In autocommit you can then continue. In a failed transaction, [roll back the transaction or savepoint](Error-Handling.md#recovering-a-transaction-or-savepoint).
Keep the transaction handle alive and include rollback in the [cleanup budget](Event-Loop.md#execution-and-cleanup-deadlines).

For an active synchronous COPY transfer, use the reader's [`cancel()`](Bulk-Transfer.md#stopping-a-reader-early) or the writer's [`abort()`](Bulk-Transfer.md#aborting-copy-and-handling-errors) on the owning thread to perform protocol cleanup.
Both accept [SQLSTATE `57014` as completed cleanup](Bulk-Transfer.md#cancellation-and-abortion), even when a separate cancellation or server timeout caused it.
For [nonblocking COPY](Nonblocking-COPY.md#stopping-a-transfer), `try_abort()` also accepts `57014`. Both `reader.drain()` and `reader.try_drain()` propagate it as `query_canceled`.

## Cancelling a blocking operation

```c++
// connection
[[nodiscard]] auto make_cancel_handle() -> cancel_handle;
```

```c++
// cancel_handle
void cancel();
```

With manual I/O, you can create a handle after `send()` and before `get_result()`.
For a [streamed query](Transaction.md#stopping-a-stream-early), you can also create it between reads while the response is pending.
Continue reading after dispatch, even if you have stopped processing rows.

In this example, create the handle on the connection's owning thread before a blocking call.
Pass it to a controller through a `std::promise< tao::pq::cancel_handle >` named `ready`.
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

The controller obtains the handle through the corresponding future. Choose either blocking dispatch or [nonblocking dispatch](#nonblocking-cancellation-dispatch). For blocking dispatch, call `cancel()` once during the query.

> [!WARNING]
> **Coordinate the request with the query's lifetime.** Receiving the handle does not mean the query has started.
> PostgreSQL targets the command currently running on that backend. An early request can have no effect and a late request can interrupt a subsequent command.
> Retire the handle and wait for any cancellation attempt to finish before starting unrelated work or returning the checkout.

```c++
auto handle = future.get();
// On a cancellation request while the query is running:
handle.cancel();
```

A successful return from `cancel()` confirms dispatch. The database thread must still process the original response, even if dispatch threw.
When PostgreSQL reports cancellation, `execute()`, `get_result()` or `try_get_result()` throws `tao::pq::query_canceled`.
Follow the [recovery rules](#recovering-the-connection) before continuing.

The [integration test](../test/integration/cancel_handle.cpp) shows how a second connection can observe a running query.

## Nonblocking cancellation dispatch

```c++
// cancel_handle
[[nodiscard]] auto cancel_start() -> cancel_attempt;

// cancel_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() & -> bool;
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

A return value of `true` confirms dispatch. Keep processing the [original query outcome](#cancellation-outcomes) even if dispatch fails.

* The move-only attempt keeps the original connection or pool checkout alive while dispatch is pending. A `poll()` that returns `true` or throws consumes the attempt and releases that reference immediately.
* Moving transfers ownership. Destruction or move assignment over a pending attempt abandons it, closes the cancellation socket and releases the checkout reference.
* Calling `poll()` or `interest()` on a moved-from or consumed attempt throws `std::logic_error`. Native failures during startup, socket lookup or polling throw `tao::pq::error`.
* You can transfer the attempt to another thread. Serialize access to it. Dispatch uses the original encryption requirements and runs independently of the connection's logger, polling callback and operation timeout.
* [libpq ignores `connect_timeout` during cancellation polling➚](https://www.postgresql.org/docs/17/libpq-cancel.html). The caller manages the deadline.

## Handle ownership and lifetime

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

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
