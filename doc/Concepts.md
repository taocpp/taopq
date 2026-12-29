# Ownership, lifetimes and completion

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A connection owns a PostgreSQL session. A transaction determines who can issue commands. A result owns data that the application can read after the session closes.
Track those lifetimes separately when passing objects between functions.

[Ownership](#what-must-stay-alive) · [Completion](#what-a-return-value-establishes) · [Abandonment](#blocking-and-abandonment) · [Failure](#exceptions-and-external-effects) · [Threads](#callbacks-and-threads)

## What must stay alive

| Value you retain | What it keeps alive | When to stop using it |
|---|---|---|
| [Connection pointer](Connection.md#closing-a-connection) | The same connection object or pool checkout | A closed session cannot run commands. Release all checkout owners before expecting reuse. |
| [Transaction or pipeline](Transaction.md#transaction-ordering) | Its connection and, while needed, the parent | A child takes command access until it finishes. A finished handle cannot run new commands. |
| [Prepared identifier](Statement.md#prepared-statements) | A statement name | Execution needs a matching statement on the selected session. Reset or deallocation can remove it. |
| [Dynamic parameter list](Statement.md#copying-and-combining-lists) | A snapshot of encoded arguments | Rebinding changes that list. Copies keep the old bindings. Follow the [custom trait rules](Parameter-Type-Conversion.md#return-values-and-lifetimes) for retained references. |
| [Query result](Result.md#copying-moving-and-assigning-results) | Shared result data independent of the connection | A row, field, slice or iterator still refers to the particular C++ result that produced it. Keep that object unchanged. |
| [COPY row, field or buffer](Bulk-Transfer.md#accessing-copy-fields-directly) | No independent owner | Finish reading before the reader advances, replaces the buffer, finishes or dies. |
| [Callback snapshot](Callbacks.md#callback-getter-ownership) | The registered callable when the getter returns a shared pointer | Referenced captures need their own lifetime through the last invocation. A polling function reference borrows the registration. |

An owning container stores its converted elements. Those elements can themselves borrow storage.
For example, `vector<std::string_view>()` owns the vector and its views but still depends on the named result.
Choose `vector<std::string>()` to take the text away. Check the same distinction for [aggregates and user conversions](Result-Type-Conversion.md#self-contained-and-borrowed-results).

## What a return value establishes

### Submission and pending work

| Observation | Meaning | Remaining work |
|---|---|---|
| `send()` returns | The client has submitted a statement to libpq. | Drive output and consume the response on the same owner. |
| `try_flush()` returns true | The client output buffer is empty. | Read the server response. |
| `try_get_result()` returns an empty optional | No complete result is available yet. | [Drive the query](Event-Loop.md#driving-a-query). Never resubmit just because it is pending. |

### Rows and fields

| Observation | Meaning | Remaining work |
|---|---|---|
| A complete query result has zero rows | The query returned no rows. | Choose [cardinality checks](Result.md#expected-rows-and-columns) appropriate to the query. |
| A field is SQL NULL | The row exists and this column has no value. | [Use a nullable conversion](Result-Type-Conversion.md#composing-optional-results). Empty text is a value. |
| A stream yields a row or chunk | Part of the response arrived. | [Read through completion](Transaction.md#streaming-query-results). A late error can still follow. |

### Pipeline, cancellation and COPY

| Observation | Meaning | Remaining work |
|---|---|---|
| A pipeline yields a command result | One response in a group arrived. | [Consume all responses and markers](Pipeline.md#consuming-synchronization-markers). |
| Cancellation dispatch succeeds | The request was sent. | [Read the original response](Cancellation.md). The command might have finished first. |
| A COPY writer finishes successfully | PostgreSQL accepted the transfer. | [Commit an enclosing transaction separately](Bulk-Transfer.md#writing-rows). |

## Blocking and abandonment

A synchronous operation can wait for socket readiness. The [relative timeout](Timeouts.md#client-side-waits) applies per operation.
Use a [shared deadline](Timeouts.md#one-deadline-for-a-request) across operations. Neither setting preempts application code.
[Large objects](Large-Object.md) use blocking native operations outside these waits.

For nonblocking work, keep the owner and drive the [next pending step](Event-Loop.md#polling-an-attempt).
The application controls scheduling, deadlines and abandonment. Callbacks and conversions still run synchronously.
A synchronous transaction destructor can wait for rollback. Abandoning a transaction created with `transaction_start()` or `subtransaction_start()` closes its session.
See [transaction destruction](Transaction.md#transaction-destruction) for mixed cases and [COPY abandonment](Nonblocking-COPY.md#copy-ownership-and-recovery) for unfinished transfers.

## Exceptions and external effects

A failure before submission can leave the database untouched. A conversion can throw after a successful write.
Loss of confirmation during commit can leave the outcome unknown. Conversely, cleanup can close the connection after PostgreSQL has confirmed success.
Use the [recovery table](Error-Handling.md#recovery) to decide what to do with the owner, session and application data independently.

## Callbacks and threads

An owner keeps an object alive. It does not serialize access.
[Coordinate the entire command](Connection.md#thread-safety) across threads, including reads and cleanup. Use separate sessions for concurrent commands.
Within a call, [reentrancy rules](Callbacks.md#callback-reentrancy) restrict operations on the observed connection.
[Callback failures](Error-Handling.md#application-exceptions) propagate, are saved for retrieval or are suppressed according to the callback's role.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
