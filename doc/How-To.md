# Find a task

[Manual](TOC.md) · [By API](API.md)

For a first application, [build the tutorial](Getting-Started.md). For an existing call, [find the public name](API.md).
The recipes below assume the [supported database settings](Requirements.md#database-requirements).

## Build a query with optional filters

1. Write fixed SQL with one position per value. Use [`quote_identifier()`](Connection.md#quoting-identifiers) for each dynamic identifier and choose keywords from a fixed set.
2. Start a [`parameter<>` list](Statement.md#dynamic-parameters). Use [`bind_placeholder()`](Statement.md#binding-and-generating-placeholders) for each filter present. Reuse a returned placeholder to use the same value twice.
3. For many values, [bind a range](Statement.md#binding-a-range) or pass a [single SQL array](Parameter-Type-Conversion.md#explicit-array-conversion). Choose how an empty input affects the query before generating SQL.
4. Pass the SQL and the list separately to [`execute()`](Statement.md#execute). For repeated SQL on the same session, [prepare it once](Prepared-Statements.md).

## Choose a result conversion

| Expected result | Call | Check |
|---|---|---|
| Exactly one non-null integer | `r.as<int>()` | A missing row is a [`result_error`](Result.md#expected-rows-and-columns). |
| Zero or one row with a non-null integer | `r.optional<int>()` | An empty optional means no row. A NULL field throws. |
| One row with a nullable integer | `r.as<std::optional<int>>()` | An empty optional means SQL NULL. |
| Either kind of absence | `r.optional<std::optional<int>>()` | [Test the outer optional first](Result-Type-Conversion.md#composing-optional-results). |
| A known number of updated rows | `r.expect_rows_affected(n)` | [Check before committing](Result.md#explicit-result-assertions). |
| Many rows | `r.iter<T>()` or `r.vector<T>()` | [Convert on demand](Result.md#typed-iteration) or [collect a container](Result.md#container-conversions). Check [nested borrows](Concepts.md#what-must-stay-alive). |

For named fields, check [case and quoting](Result.md#basics). For a struct, [register an aggregate](Aggregate-Support.md#example) or supply [custom conversions](Headers.md#customizing-taopq).

## Reuse a connection safely

1. [Choose a pool limit](Connection-Pool.md#connection-limits). The default preserves session state. If borrowers require a reset, [configure it before checkout](Connection-Pool.md#resetting-sessions-on-checkout).
2. [Borrow once](Connection-Pool.md#borrowing-connections) for work sharing a transaction, prepared statement, temporary table or notification subscription.
3. [Finish pending work](Error-Handling.md#recovery). To prevent reuse of that session, [mark it for discard](Connection-Pool.md#discard-on-return).
4. [Release all owners](Connection-Pool.md#ownership-and-return), including saved connection pointers. For pool exhaustion see [capacity recovery](Error-Handling.md#pool-exhaustion).

## Recover from failure

- **A duplicate should leave the existing row unchanged.** Use [a targeted `ON CONFLICT` clause](Getting-Started.md#ignoring-a-duplicate).
- **One statement can fail inside a transaction.** [Create a savepoint first](Getting-Started.md#recover-from-an-expected-error). Catch the expected error and explicitly roll back the child before continuing through its parent.
- **A result conversion fails.** Use `conversion_error::diagnostics` to [find the failing row](Result-Type-Conversion.md#find-the-failing-row) without repeating the query. Check [what you can still inspect](Result-Type-Conversion.md#after-a-conversion-failure).
- **An operation throws.** [Choose the handler](Error-Handling.md#choosing-an-exception-handler) and check [what remains usable](Error-Handling.md#recovery). For a server error, inspect the [SQL diagnostics](Error-Handling.md#structured-diagnostics).
- **Commit fails or the session closes.** [Determine the transaction outcome](Error-Handling.md#transaction-outcomes). Reconcile an unknown outcome before repeating a write.
- **A serialization failure or deadlock occurs.** [Check replay safety](Transaction.md#failure-and-replay-rules) before using [transaction retries](Transaction.md#retrying-transactions).
- **A request runs too long.** [Choose a server or client limit](Timeouts.md#choosing-a-timeout). To stop pending work, [request cancellation](Cancellation.md) and consume the original response.

## Move data or reduce waits

| Goal | Procedure |
|---|---|
| Bound memory for a sequential query | [Stream rows or chunks](Transaction.md#streaming-query-results). For server-side positioning, [use a cursor](Transaction.md#postgresql-cursors). |
| Queue independent commands | [Enter a pipeline](Pipeline.md), then [handle errors and markers](Pipeline.md#consuming-synchronization-markers). |
| Load or extract a table | Check the [COPY format](Bulk-Transfer.md#copy-format-and-encoding). [Write](Bulk-Transfer.md#writing-rows) or [read](Bulk-Transfer.md#reading-rows), then [finish](Bulk-Transfer.md#finishing-a-transfer). |
| Transfer binary data | [Bind a byte buffer](Binary-Data.md) for a single value, [handle a binary COPY stream](Bulk-Transfer.md#reading-binary-copy-data) or [open a large object](Large-Object.md#opening-an-existing-large-object) for seekable access. |
| Run an event loop | [Drive one request](Event-Loop.md), [multiplex sockets](Event-Loop.md#multiple-concurrent-operations) or [process COPY in batches](Nonblocking-COPY.md#reading-in-batches). |

## Observe a session

- [Read server and TLS metadata](Session.md#connection-and-server-metadata) or [inspect connection readiness](Session.md#checking-status).
- [Collect warnings](Notifications.md#server-notices-and-warnings) or [receive LISTEN/NOTIFY messages](Notifications.md#receiving-a-notification). Decide who owns the [callback captures](Callbacks.md#callback-getter-ownership).
- [Redact parameters](Logging.md#logging-query-parameters) before enabling application logs. Check [native trace restrictions](Session.md#native-protocol-tracing) before recording protocol traffic.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
