# Performance

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Measure the complete operation, including conversion, network waits and server execution. For large results, compare peak memory and time to the first row as well as total time.

| Cost to investigate | Where to start |
|---|---|
| Session setup | [Reuse connections](#reuse-connections) |
| Repeated SQL | [Prepare statements](#use-prepared-statements) |
| Network waits | [Pipeline commands](#pipeline-mode) or [transfer rows with COPY](#bulk-transfer) |
| Large results or a slow first row | [Choose how to consume results](#choosing-how-to-consume-results) |
| Client allocations | [Build parameter lists](#building-dynamic-parameter-lists) and [choose how to convert rows](#conversion) |

## Choosing how to consume results

Start with `execute()` for an ordinary query. For larger results, decide [how many rows to retrieve at once](#retrieval), [when to convert them](#conversion) and [who handles socket waits](#scheduling).

### Retrieval

| What you need | Approach | What you receive |
|---|---|---|
| An ordinary query result | [`execute()`](Statement.md#execute) | The complete result |
| An ordinary query result in an event loop | [`execute_start()`](Event-Loop.md#running-one-statement) | The complete result when the attempt finishes |
| A large sequential scan | `send()` and [`set_chunk_mode(n)`](Transaction.md#streaming-query-results) | Up to `n` rows per result |
| Individual rows as they arrive | `send()` and [`set_single_row_mode()`](Transaction.md#streaming-query-results) | One row per result |
| Batches on demand or the option to stop early | [PostgreSQL cursor](Transaction.md#postgresql-cursors) | One result per `FETCH` |
| Bulk data transfer | [COPY](Bulk-Transfer.md) | A stream of rows or raw data |
| At most a known number of rows | SQL [`LIMIT`➚](https://www.postgresql.org/docs/current/queries-limit.html) | Only the requested subset |

> [!IMPORTANT]
> - `result.iter<T>()` converts rows on demand. The result is already in memory.
> - `execute_start()` gives you control over socket waits. It still collects the complete result before delivering it.
> - `set_chunk_mode(n)` limits the number of rows in each result. The size in bytes depends on the data.

For a large sequential query, start with chunk mode. Grouping rows into chunks reduces the number of result objects you process.
Choose single-row mode when you want to handle each row without waiting for a batch.
Select either mode immediately after `send()`, before reading input. Read through the [final result](Transaction.md#streaming-query-results) to confirm success.

### Conversion

Use the same conversion methods on a complete result or an individual chunk.
The [streaming example](../example/streaming/main.cpp) uses `iter<int>()` to sum 100,000 integers in chunks of up to 256 rows.

| Method | When conversion happens | Additional storage |
|---|---|---|
| [`result.as<T>()`](Result.md#as-and-optional) | Once per call for a result with exactly one row | The converted value |
| [`result.iter<T>()`](Result.md#typed-iteration) | Each time you access a row | No additional container |
| [`result.vector<T>()`](Result.md#container-conversions) | All rows when you call it | A vector of converted values |
| [Row and field access](Result.md#field-access) | When you convert selected fields | Depends on the requested types |

Reading the same row again through `iter<T>()` repeats the conversion.
If you need every value several times, `vector<T>()` lets you convert each row once and reuse the values.
Keep the result alive and unchanged while using [values that borrow its storage](Result.md#borrowing-and-temporaries).

### Scheduling

| Operation | Synchronous calls | Application-managed socket waits |
|---|---|---|
| Ordinary query | [`execute()`](Statement.md#execute) | [`execute_start()`](Event-Loop.md#running-one-statement) |
| Single-row or chunked query | [`get_result()`](Transaction.md#waiting-for-a-result) | [`try_get_result()` and manual I/O](Event-Loop.md#driving-a-query) |
| [Cursor commands](Transaction.md#postgresql-cursors) | `execute()` for each command | `execute_start()` for each command |
| COPY | [Blocking reader or writer](Bulk-Transfer.md) | [Nonblocking reader or writer](Nonblocking-COPY.md) |

## Reuse Connections

Reuse a connection for sequential commands to avoid repeated connection setup, authentication and TLS negotiation.
For concurrent work, [borrow separate connections](Connection-Pool.md#borrowing-connections).
By default, reusing a valid idle connection needs no round trip and preserves [session state](Connection-Pool.md#session-state).
If borrowers need a clean session, include the cost of [reset and reinitialization](Connection-Pool.md#resetting-sessions-on-checkout) in your measurements.

For a single statement, call [`execute()`](Statement.md#execute) on the connection or pool.
The temporary [direct transaction](Transaction.md#direct-transactions) requires no heap allocation.
Pool checkout and return, SQL and parameter conversion, and result ownership can still allocate.

## Use Prepared Statements

When a statement is executed repeatedly with different parameters, [prepared statements](Statement.md#prepared-statements) can reduce repeated work. Measure the cost of preparation over the lifetime of a session.

* The server can reuse parse analysis. PostgreSQL can reuse a generic plan or plan an execution using its parameter values. See [PostgreSQL's `PREPARE` documentation➚](https://www.postgresql.org/docs/current/sql-prepare.html).
* Each execution sends the prepared statement name and parameter values, so the SQL text only needs to be sent when preparing the statement.

Each `execute()` still waits for a response. In autocommit mode, each successful write commits independently.
Use a [transaction](Transaction.md#creating-transactions) when the writes must succeed together.
For a batch, consider a [multi-row insert](Statement.md#inserting-several-rows) or [COPY](#bulk-transfer).
For independent commands, [pipeline mode](#pipeline-mode) can reduce waits.

If a [pool initializer](Connection-Pool.md#initializing-new-connections) prepares a statement named `insert_user`, you can pass [`"insert_user"_prepared`](Statement.md#prepared-statements) at the call site.
The compiler validates the name. Even in a loop, `execute()` and `send()` use the literal directly without copying or allocating storage for the name.

## Building Dynamic Parameter Lists

| When building a parameter list | What to do |
|---|---|
| Values are available together | Pass them to one constructor, `bind()` or `reset()` call. |
| The batch size is known only at runtime | Use [`bind_range()`](Statement.md#binding-a-range). A sized range lets taoPQ reserve space up front. |
| The same combination is submitted repeatedly | Bind it into one list. Pass that list as the only parameter argument so `execute()` and `send()` can reuse its arrays. |

### Allocation and complexity

The capacity of a [dynamic parameter list](Statement.md#dynamic-parameters) limits the number of SQL positions.
It does not determine the size of the C++ object. An empty list needs no heap allocation.

Appending one position with `bind()` or `bind_placeholder()` takes amortized constant time for the parameter arrays.
Growing the arrays can take linear time in the number of positions already bound. The captured values stay in place.
Starting with an empty list, the total work on the arrays is linear in the number of positions appended individually.
Appending only empty lists allocates nothing and takes time proportional to the number of input lists.
After a failed append, the list keeps its original bindings but can retain extra array capacity. Call `reset()` to clear the list and release its arrays.

For an unsized range the arrays grow during traversal.
Converting values, traversing inputs and generating SQL have their own costs.

Copying a list or calling `reset(other)` takes linear time in the number of source positions, plus the cost of releasing any old bindings.
Copies share the captured values. Moving a list transfers its arrays in constant time, plus any cleanup of the destination.

Combining [several lists or a mix of lists and ordinary arguments](Statement.md#dynamic-parameters) can allocate temporary storage.
taoPQ borrows the lists’ encoded values. Capturing ordinary arguments can allocate separately.

## Bulk Transfer

For loading or downloading large amounts of data row by row, use [bulk transfer](Bulk-Transfer.md) via `table_writer` and `table_reader`.
COPY avoids a separate round trip per row. Typed transfer still converts each field.
The [synchronous writer](Bulk-Transfer.md#writing-rows) periodically flushes output and reuses a buffer large enough for a whole encoded row.
If you already have COPY data in the correct format, [`insert_raw()`](Bulk-Transfer.md#writing-raw-data) can send it in smaller pieces, even within a field.

## Pipeline Mode

Use a [pipeline](Pipeline.md) when you can send several commands before reading the first response.
PostgreSQL still executes them in order on one connection. If a command fails, it skips later commands until the next [synchronization marker](Pipeline.md#consuming-synchronization-markers).

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
