# Find a task

[Manual](TOC.md) · [By API](API.md)

[Run a first query](Installation.md#run-a-first-query), [work through the tutorial](Getting-Started.md) or [find a runnable example](../example/README.md).
Check the [database settings](Requirements.md#database-requirements) for the types you use.

- **Query** · [Build filters](#build-a-query-with-optional-filters) · [Write rows](#write-rows) · [Read results](#choose-a-result-conversion)
- **Connections** · [Choose transaction boundaries](Transaction.md#choosing-a-transaction-type) · [Reuse a connection](#reuse-a-connection-safely) · [Observe a session](#observe-a-session)
- **Large workloads** · [Choose how to consume results](Performance.md#choosing-how-to-consume-results) · [Stream results](Transaction.md#streaming-query-results) · [Limit result memory](Performance.md#memory-consumption) · [Transfer data](#move-data-or-reduce-waits) · [Improve performance](Performance.md)
- **Waiting and concurrency** · [Set timeouts](Timeouts.md#choosing-a-timeout) · [Cancel work](Cancellation.md#choosing-a-cancellation-strategy) · [Use an event loop](Event-Loop.md) · [Use coroutines](Coroutines.md) · [Run more queries than connections](Connection-Pool.md#scheduling-more-requests-than-connections)
- **Errors** · [Diagnose failures](Error-Handling.md#structured-diagnostics) · [Recover from failure](#recover-from-failure)

## Build a query with optional filters

Pass values separately to [`execute()`](Statement.md#execute). Choose the SQL according to what an absent or empty input means.

| What the caller wants | How to write the query |
|---|---|
| Match one value | Use [`WHERE name = $1`](Statement.md#positional-parameters). Pass the original text, including any quotes. |
| Match NULL when the input is absent | Use [`WHERE city IS NOT DISTINCT FROM $1`](Parameter-Type-Conversion.md#null) with `std::optional`. |
| Skip a filter when the input is absent | Add the condition and [bind its placeholder](Statement.md#binding-and-generating-placeholders) only when the input is present. |
| Match any value in a list | Pass a vector to [`WHERE name = ANY($1)`](Statement.md#matching-a-list-of-values). An empty vector matches no rows. |
| Choose a table, column or sort direction | [Quote each identifier](Connection.md#quoting-identifiers) and choose keywords such as `ASC` and `DESC` from a fixed set. |

For repeated SQL on one session, [prepare it once](Prepared-Statements.md). For a pool, [prepare it on each connection](Connection-Pool.md#initializing-new-connections).

## Write rows

- [Read a generated ID](Result.md#reading-a-generated-id) with `INSERT … RETURNING`. Use [`ON CONFLICT`](Getting-Started.md#ignoring-a-duplicate) to skip a specific kind of duplicate.
- [Check an update with `expect_rows_affected(n)`](Result.md#explicit-result-assertions) before committing so you can roll back an unexpected change.
- [Insert several rows in one statement](Statement.md#inserting-several-rows) or [load a table with COPY](Bulk-Transfer.md#writing-rows).

## Choose a result conversion

| Expected result | Call | Check |
|---|---|---|
| Exactly one non-null integer | `r.as<int>()` | A missing row is a [`result_error`](Result.md#expected-rows-and-columns). |
| Zero or one row with a non-null integer | `r.optional<int>()` | An empty optional means no row. A NULL field throws. |
| One row with a nullable integer | `r.as<std::optional<int>>()` | An empty optional means SQL NULL. |
| Either kind of absence | `r.optional<std::optional<int>>()` | [Test the outer optional first](Result-Type-Conversion.md#composing-optional-results). |
| One row containing an integer array | `r.as<std::vector<int>>()` | [Decode one array](Result-Type-Conversion.md#array-syntax-and-dimensions). Use `r.as_container<std::vector<int>>()` for one integer per row. |
| Many rows | `r.iter<T>()` or `r.as_container<C>()` | [Convert on demand](Result.md#typed-iteration) or [collect a container](Result.md#container-conversions). Check [nested borrows](Concepts.md#what-must-stay-alive). |

Both `iter<T>()` and `as_container<C>()` [convert rows already in memory](Performance.md#conversion). To limit how many rows you hold at once, [stream rows in chunks](Transaction.md#streaming-query-results).

For a literal column name, use [`row[ tao::pq::exact_name( name ) ]`](Result.md#column-names) to preserve case and embedded quotes.
For a struct, [register an aggregate](Aggregate-Support.md#example) or supply [custom conversions](Headers.md#customizing-taopq).

## Reuse a connection safely

1. [Choose a pool limit](Connection-Pool.md#connection-limits) and [decide how to isolate session state](Connection-Pool.md#session-state). The default preserves session state between borrowers.
2. [Choose a checkout method](Connection-Pool.md#choosing-a-checkout-method) and [borrow once](Connection-Pool.md#borrowing-connections) for work sharing a transaction, temporary table, notification subscription or statement prepared on that session. To execute a statement by name across checkouts, [prepare it on every session](Connection-Pool.md#initializing-new-connections).
3. [Finish pending work](Error-Handling.md#returning-a-pooled-connection). To prevent reuse of that session, [mark it for discard](Connection-Pool.md#discard-on-return).
4. [Release all owners](Connection-Pool.md#ownership-and-return), including [saved connection pointers](Transaction.md#pool-checkouts). For pool exhaustion see [capacity recovery](Error-Handling.md#pool-exhaustion).

## Recover from failure

- **A COPY transfer fails.** [Check what can be retried](Bulk-Transfer.md#stopping-early-and-recovering-from-failures) and [decide whether to reuse the connection](Bulk-Transfer.md#connection-reuse-and-retry-decisions).
- **Can I reuse a connection after an error?** Follow the [recovery checklist](Error-Handling.md#can-i-reuse-the-connection) or [look up the failure](Error-Handling.md#connection-reuse-after-failure).
- **PostgreSQL cannot determine a parameter type (`42P18`).** [Cast the placeholder](Statement.md#parameter-types) where SQL provides no type information.
- **A parent transaction cannot send a command.** [Check which handle is current](Transaction.md#transaction-ordering) and [finish outstanding operations](Transaction.md#ownership-during-other-operations).
- **Part of a transaction can fail.** [Create a savepoint first](Transaction.md#using-savepoints). Catch the expected error and explicitly roll back the child before continuing through its parent.
- **PostgreSQL says the transaction is aborted (`25P02`).** [Find the original error and roll back](Error-Handling.md#recovering-a-transaction-or-savepoint) before sending more work.
- **A pipeline command fails.** [Choose a recovery action](Pipeline.md#recovering-from-failures) and [check which groups may have committed](Pipeline.md#later-groups-can-still-execute).
- **A result conversion fails.** Use `conversion_error::diagnostics` to [find the failing row](Result-Type-Conversion.md#find-the-failing-row) without repeating the query. Check [what you can still inspect](Result-Type-Conversion.md#after-a-conversion-failure).
- **An operation throws.** [Choose the handler](Error-Handling.md#choosing-an-exception-handler). For a server error, inspect the [SQL diagnostics](Error-Handling.md#structured-diagnostics).
- **Commit fails or the session closes.** [Determine the commit outcome](Transaction.md#top-level-commit-outcomes). [Reconcile an uncertain write](Error-Handling.md#reconciling-an-uncertain-write) before repeating it.
- **Rollback fails.** [Check whether rollback began](Transaction.md#rollback-outcomes) before trying to reuse the handle or connection.
- **A serialization failure or deadlock occurs.** [Check replay safety](Transaction.md#failure-and-replay-rules) before using [transaction retries](Transaction.md#retrying-transactions).
- **A request runs too long.** [Limit a statement](Timeouts.md#limiting-a-statement) or [set one deadline for the request](Timeouts.md#one-deadline-for-a-request). To stop pending work, [request cancellation](Cancellation.md) and consume the original response.

## Move data or reduce waits

| Goal | Procedure |
|---|---|
| Limit the number of rows held at once | [Stream rows in chunks](Transaction.md#streaming-query-results). For control over when to fetch another batch, [use a cursor](Transaction.md#postgresql-cursors). |
| Stop reading a stream early | [Choose whether to drain, cancel, roll back or close](Transaction.md#stopping-a-stream-early). |
| Handle a slow consumer | [Pause input and resume when the consumer has capacity](Event-Loop.md#consumer-backpressure). |
| Reduce waits between SQL commands | [Compare pipeline mode with alternatives](Pipeline.md#choosing-pipeline-mode). |
| Limit pipeline memory and outstanding work | [Choose a submission strategy](Pipeline.md#choosing-a-submission-strategy) and [bound retained data](Pipeline.md#what-to-limit). Try the [pipeline example](../example/pipeline/main.cpp). |
| Match pipeline results to submitted commands | [Track requests and markers](Pipeline.md#matching-results-to-commands) and [recognize command completion](Pipeline.md#recognizing-command-completion). |
| Choose which pipeline writes commit together | [Compare synchronization groups and explicit transactions](Pipeline.md#transactions-and-synchronization). |
| Choose an import or export strategy | [Compare COPY with other ways to write and read data](Bulk-Transfer.md#choosing-a-bulk-transfer-strategy). |
| Load or extract a table | Check the [COPY format](Bulk-Transfer.md#copy-format-and-encoding). [Write](Bulk-Transfer.md#writing-rows) or [read](Bulk-Transfer.md#reading-rows), then [finish](Bulk-Transfer.md#finishing-a-transfer). |
| Bound memory during COPY | [Budget for buffers and queues](Bulk-Transfer.md#bounding-application-memory). In an event loop, [pause reads](Nonblocking-COPY.md#reading-in-batches) or [pause the producer](Nonblocking-COPY.md#writing-in-batches). |
| Keep COPY data after advancing the reader | [Copy borrowed values or convert to owning types](Bulk-Transfer.md#keeping-data-across-reads) before the next read. |
| Stop COPY early | [Choose whether to drain, cancel or abort](Bulk-Transfer.md#choosing-how-to-stop). In an event loop, [drive cleanup to completion](Nonblocking-COPY.md#stopping-a-transfer). |
| Check whether COPY succeeded | Check the [final read or drain](Bulk-Transfer.md#recognizing-reader-completion) or [writer completion](Bulk-Transfer.md#recognizing-writer-completion), then [finish any enclosing transaction](Bulk-Transfer.md#completing-the-transaction). |
| Transfer binary data | [Bind a byte buffer](Binary-Data.md#binary-parameters), [send bytes without hexadecimal encoding](Binary-Data.md#binary-wire-format), [handle a binary COPY stream](Bulk-Transfer.md#reading-binary-copy-data) or [open a large object](Large-Object.md#opening-an-existing-large-object) for seekable access. |
| Run an event loop | [Run one statement](Event-Loop.md#running-one-statement), [stream chunks](Event-Loop.md#streaming-a-query), [multiplex sockets](Event-Loop.md#multiple-concurrent-operations) or [process COPY in batches](Nonblocking-COPY.md#reading-in-batches). |
| Compose operations in a coroutine | [Write and drive a task](Event-Loop.md#composing-attempts-with-coroutines) or [roll back after an error](Event-Loop.md#exceptions-and-recovery). |
| Stream a query in a coroutine | [Await each result](Event-Loop.md#awaiting-stream-results) through the terminal response. |
| Use COPY in a coroutine | [Await startup, reads, writer progress and completion](Nonblocking-COPY.md#awaiting-copy-operations). |
| Give other handlers a turn during a transfer | [Yield from a task](Event-Loop.md#yielding-to-the-event-loop) or [schedule separate batches](Event-Loop.md#batch-tasks). |
| Use an existing event loop | [Compare Boost.Asio, GLib, libevent, libuv and Qt](Integrations.md) and build a standalone example. |
| Run tasks with callbacks on GLib, libevent, libuv or Qt | [Create a task group](Task-Groups.md#choose-a-framework), [share error handling](Task-Groups.md#share-error-handling) or [abandon a request](Task-Groups.md#abandonment-and-shutdown). |
| Await a task in Boost.Asio or standalone Asio | [Enable experimental direct awaiting](Integrations.md#awaiting-tasks-in-asio). |

## Observe a session

- [Read server and TLS metadata](Session.md#connection-and-server-metadata) or [inspect connection readiness](Session.md#checking-status).
- [Collect warnings](Notifications.md#server-notices-and-warnings) or [receive LISTEN/NOTIFY messages](Notifications.md#receiving-a-notification). Decide who owns the [callback captures](Callbacks.md#callback-getter-ownership).
- [Redact parameters](Logging.md#logging-query-parameters) before enabling application logs. Check [native trace restrictions](Session.md#native-protocol-tracing) before recording protocol traffic.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
