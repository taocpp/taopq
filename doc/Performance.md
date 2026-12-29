# Performance

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Measure the complete operation, including conversion, network waits and server execution. For large results, compare peak memory and time to the first row as well as total time.

| Cost to investigate | Where to start |
|---|---|
| Session setup | [Reuse connections](#reuse-connections) |
| Repeated SQL | [Prepare statements](#use-prepared-statements) |
| Network waits | [Pipeline commands](#pipeline-mode) or [transfer rows with COPY](#bulk-transfer) |
| Large results or a slow first row | [Choose between buffered conversion and streaming](#type-conversion) |
| Client allocations | [Build parameter lists](#building-dynamic-parameter-lists) and [choose conversions](#type-conversion) |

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

```c++
const auto insert_user = conn->prepare(
   "insert_user",
   "INSERT INTO users (name, age) VALUES ($1, $2)" );

conn->execute( insert_user, "Morgan", 42 );
conn->execute( insert_user, "Tom", 41 );
```

Each `execute()` still waits for a response and commits independently here.
Use a [transaction](Transaction.md#creating-transactions) when the writes must succeed together.
For a batch, consider a [multi-row insert](Statement.md#inserting-several-rows) or [COPY](#bulk-transfer).
For independent commands, [pipeline mode](#pipeline-mode) can reduce waits.

If a [pool initializer](Connection-Pool.md#initializing-new-connections) prepares the statement, you can use `"insert_user"_prepared` at the call site.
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

With [several lists or a mix of lists and ordinary arguments](Statement.md#dynamic-parameters), taoPQ builds temporary arrays of types, value pointers, lengths and formats.
These arrays and the owner pointers for ordinary arguments share one buffer. The current implementation provides inline space for up to 16 SQL positions and requests one heap buffer for larger submissions.
The limit counts bound positions across all arguments, including each column of a composite value. Empty lists contribute no positions.
taoPQ borrows the lists’ encoded values without copying their shared owners. Capturing ordinary arguments can still allocate separately.

## Bulk Transfer

For loading or downloading large amounts of data row by row, use [bulk transfer](Bulk-Transfer.md) via `table_writer` and `table_reader`.
COPY avoids a separate round trip per row. Typed transfer still converts each field.
The [synchronous writer](Bulk-Transfer.md#writing-rows) periodically flushes output and reuses a buffer large enough for a whole encoded row.
If you already have COPY data in the correct format, [`insert_raw()`](Bulk-Transfer.md#writing-raw-data) can send it in smaller pieces, even within a field.

## Pipeline Mode

Use a [pipeline](Pipeline.md) when you can send several commands before reading the first response.
PostgreSQL still executes them in order on one connection. If a command fails, it skips later commands until the next [synchronization marker](Pipeline.md#consuming-synchronization-markers).

## Type Conversion

To limit the number of rows per result or start processing before the whole result arrives, [stream rows or chunks](Transaction.md#streaming-query-results).

For rows already in memory, choose according to how often you need each value.
Use [`rows.iter<T>()`](Result.md#typed-iteration) to convert only the rows you access. Reading the same row again repeats the conversion.
If you need every value several times, [`rows.vector<T>()`](Result.md#container-conversions) converts each row once and stores the values in a separate vector.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
