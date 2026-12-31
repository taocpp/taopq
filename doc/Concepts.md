# Ownership, lifetimes and completion

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A connection owns a PostgreSQL session. A transaction determines who can issue commands. A result owns data that the application can read after the session closes.

[Command access](#who-can-issue-commands) · [Ownership](#what-must-stay-alive) · [Completion](#what-a-return-value-establishes) · [Abandonment](#blocking-and-abandonment) · [Failure](#exceptions-and-external-effects) · [Threads](#callbacks-and-threads)

## Who can issue commands

When transactions are nested, issue commands through the [innermost transaction](Transaction.md#transaction-ordering).
Start with an idle connection and follow how command access changes.

```c++
const auto parent = connection->transaction();
const auto child = parent->subtransaction();  // Child is current.
const auto rows = child->execute( "SELECT 42" );
child->commit();                              // Parent is current.
parent->rollback();                           // Connection is idle.
const auto answer = rows.as< int >();         // Still 42.
```

The parent stays alive while the child is current. Releasing the savepoint restores the parent's command access.
The parent can still roll back changes to table rows. The result remains readable because it owns its data.

When combining operations, ask what keeps each object alive, what invalidates its views, who can act next and what PostgreSQL has confirmed.

## What must stay alive

| Value you retain | What it keeps alive | When to stop using it |
|---|---|---|
| [Connection pointer](Connection.md#closing-a-connection) | The same connection object or pool checkout | A closed session cannot run commands. Release all checkout owners before expecting reuse. |
| [Transaction](Transaction.md#transaction-ordering) or [pipeline](Pipeline.md#pipeline-ownership) | Its connection and any parent until it finishes | A finished handle cannot issue commands or retain a checkout. A [saved connection pointer](Connection-Pool.md#ownership-and-return) still retains it. |
| [Prepared identifier](Statement.md#prepared-statements) | A statement name | Execution needs a matching statement on the selected session. Reset or deallocation can remove it. |
| [Dynamic parameter list](Statement.md#copying-and-combining-lists) | A snapshot of encoded arguments | Rebinding changes that list. Copies keep the old bindings. Follow the [custom trait rules](Parameter-Type-Conversion.md#return-values-and-lifetimes) for retained references. |
| [Query result](Result.md#copying-moving-and-assigning-results) | Shared result data independent of the connection | A row, field, slice or iterator still refers to the particular C++ result that produced it. Keep that object unchanged. |
| [Typed query view](Result.md#typed-iteration) | Owns a result from an rvalue or borrows an lvalue | Keep the view alive for iterators and any borrowed result alive and unchanged. |
| [COPY row, field or buffer](Bulk-Transfer.md#accessing-copy-fields-directly) | No independent owner | Finish reading before the reader advances, replaces the buffer, finishes or dies. |
| [Callback snapshot](Callbacks.md#callback-getter-ownership) | The registered callable when the getter returns a shared pointer | Referenced captures need their own lifetime through the last invocation. A polling function reference borrows the registration. |

An owning container stores its converted elements. Those elements can themselves borrow storage.
For example, the views in `rows.as_container<std::vector<std::string_view>>()` borrow text from `rows`.
Collect `std::string` values to keep the text after `rows` is destroyed. Check the same distinction for [aggregates and user conversions](Result-Type-Conversion.md#self-contained-and-borrowed-results).

## What a return value establishes

### Statements and transactions

| Observation | Meaning | Remaining work |
|---|---|---|
| [`execute()`](Transaction.md#statement-execution) returns | The statement succeeded. | Finish any explicit transaction. A later conversion failure cannot undo an autocommit write. |
| [A savepoint is released](Transaction.md#releasing-a-savepoint) | Its changes belong to the parent. | Finish the enclosing transaction. |
| [A top-level database transaction commits](Transaction.md#top-level-commit-outcomes) | PostgreSQL confirmed the commit. | Preserve that outcome even if subsequent cleanup closes the connection. |

### Submission and pending work

| Observation | Meaning | Remaining work |
|---|---|---|
| [`execute_start()`](Event-Loop.md#running-one-statement) returns | The query attempt owns the pending response. | Poll it until completion or failure. |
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
| A [pipeline command completes](Pipeline.md#recognizing-command-completion) | Its transaction can still fail. | [Read through the synchronization marker](Pipeline.md#consuming-synchronization-markers). |
| A pipeline yields a synchronization marker | The group ended, possibly with errors. | [Check the group outcome](Pipeline.md#what-confirms-a-commit). An explicit transaction remains open. |
| Cancellation dispatch succeeds | The request was sent. | [Read the original response](Cancellation.md). The command might have finished first. |
| A COPY writer finishes successfully | PostgreSQL accepted the transfer. | [Commit an enclosing transaction separately](Bulk-Transfer.md#writing-rows). |

## Blocking and abandonment

A synchronous operation can wait for socket readiness. The [relative timeout](Timeouts.md#client-side-waits) applies per operation.
Use a [shared deadline](Timeouts.md#one-deadline-for-a-request) across operations. Neither setting preempts application code.
[Large objects](Large-Object.md) use blocking native operations outside these waits.

For nonblocking work, keep the owner and [poll the attempt](Event-Loop.md#polling-an-attempt) or [drive the query](Event-Loop.md#driving-a-query).
The application controls scheduling, deadlines and abandonment. Callbacks and conversions still run synchronously.
You can [choose how to retrieve and convert rows](Performance.md#choosing-how-to-consume-results) independently of who handles socket waits.
A synchronous transaction destructor can wait for rollback. Abandoning a transaction created with `transaction_start()` or `subtransaction_start()` closes its session.
See [transaction destruction](Transaction.md#transaction-destruction) for mixed cases and [COPY abandonment](Nonblocking-COPY.md#copy-ownership-and-recovery) for unfinished transfers.

## Exceptions and external effects

If parameter conversion fails before submission, the statement never reaches PostgreSQL.
If [result conversion fails](Result-Type-Conversion.md#after-a-conversion-failure), the statement has already run. Inspect the retained result before considering another write.
Loss of confirmation during commit can leave the outcome unknown. Conversely, cleanup can close the connection after PostgreSQL has confirmed success.
Use the [recovery table](Error-Handling.md#connection-reuse-after-failure) to decide what to do with the owner, session and application data independently.

## Callbacks and threads

An owner keeps an object alive. It does not serialize access.
[Coordinate the entire command](Connection.md#thread-safety) across threads, including reads and cleanup. Use separate sessions for concurrent commands.
Threads can [read a completed result](Result.md#reading-results-across-threads) independently of the connection.
Within a call, [reentrancy rules](Callbacks.md#callback-reentrancy) restrict operations on the observed connection.
[Callback failures](Error-Handling.md#application-exceptions) propagate, are saved for retrieval or are suppressed according to the callback's role.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
