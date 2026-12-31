# Performance

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Measure the complete operation, including conversion, network waits and server execution. For large results, compare peak memory and time to the first row as well as total time.

| Cost to investigate | Where to start |
|---|---|
| Session setup | [Reuse connections](#reuse-connections) |
| Repeated SQL | [Prepare statements](#use-prepared-statements) |
| Network waits | [Pipeline commands](#pipeline-mode) or [transfer rows with COPY](#bulk-transfer) |
| Large results or a slow first row | [Choose how to consume results](#choosing-how-to-consume-results) |
| High peak memory | [Check result lifetimes](#keeping-results-alive) and [choose a chunk size](#choosing-a-chunk-size) |
| Client allocations | [Build parameter lists](#building-dynamic-parameter-lists) and [choose how to convert rows](#conversion) |

## Choosing how to consume results

Start with `execute()` for an ordinary query. For larger results, decide [how many rows to retrieve at once](#retrieval), [when to convert them](#conversion) and [who handles socket waits](#scheduling).

### Retrieval

| What you need | Approach | What you receive |
|---|---|---|
| An ordinary query result | [`execute()`](Statement.md#execute) | The complete result |
| An ordinary query result in an event loop | [`execute_start()`](Event-Loop.md#running-one-statement) | The complete result when the attempt finishes |
| A large scan in an event loop | [`stream_start()`](Event-Loop.md#streaming-a-query) and `poll_next()` | Up to `rows_per_chunk` rows per result |
| A large scan with manual submission | `send()` and [`set_chunk_mode()`](Transaction.md#streaming-query-results) | Up to `rows_per_chunk` rows per result |
| Individual rows as they arrive | `send()` and [`set_single_row_mode()`](Transaction.md#streaming-query-results) | One row per result |
| Batches on demand or the option to [stop early](Transaction.md#stopping-a-stream-early) | [PostgreSQL cursor](Transaction.md#postgresql-cursors) | One result per `FETCH` |
| Bulk data transfer | [COPY](Bulk-Transfer.md) | A stream of rows or raw data |
| At most a known number of rows | SQL [`LIMIT`➚](https://www.postgresql.org/docs/current/queries-limit.html) | Only the requested subset |

> [!IMPORTANT]
> - `result.iter<T>()` converts rows on demand. The result is already in memory.
> - `execute_start()` gives you control over socket waits. It still collects the complete result before delivering it.
> - Both `stream_start()` and `set_chunk_mode()` use `rows_per_chunk` to limit the number of rows in each result. The size in bytes depends on the data.

For a large sequential query, start with chunk mode. Grouping rows into chunks reduces the number of result objects you process.
For individual rows, use `.rows_per_chunk = 1` in an event loop or select single-row mode manually.
For manual retrieval, select either mode immediately after `send()`, before reading input. Read through the [final result](Transaction.md#streaming-query-results) to confirm success.

### Conversion

Use the same conversion methods on a complete result or an individual chunk.
The [streaming example](../example/streaming/main.cpp) uses `iter<int>()` to sum 100,000 integers in chunks of up to 256 rows.

| Method | When conversion happens | Additional storage |
|---|---|---|
| [`result.as<T>()`](Result.md#as-and-optional) | Once per call for a result with exactly one row | The converted value |
| [`result.iter<T>()`](Result.md#typed-iteration) | Each time you access a row | No additional container |
| [`result.as_container<C>()`](Result.md#container-conversions) | All rows when you call it | A container of converted values |
| [Row and field access](Result.md#field-access) | When you convert selected fields | Depends on the requested types |

Reading the same row again through `iter<T>()` repeats the conversion.
If you need every value several times, `as_container<C>()` lets you convert each row once and reuse the values.
Keep the result alive and unchanged while using [values that borrow its storage](Result.md#borrowing-and-temporaries).

### Scheduling

| Operation | Synchronous calls | Application-managed socket waits |
|---|---|---|
| Ordinary query | [`execute()`](Statement.md#execute) | [`execute_start()`](Event-Loop.md#running-one-statement) |
| Chunked query | [`get_result()`](Transaction.md#waiting-for-a-result) | [`stream_start()`](Event-Loop.md#streaming-a-query) and `poll_next()` |
| Manual streaming, including single-row mode | [`get_result()`](Transaction.md#waiting-for-a-result) | [`try_get_result()` and manual I/O](Event-Loop.md#driving-a-query) |
| [Cursor commands](Transaction.md#postgresql-cursors) | `execute()` for each command | `execute_start()` for each command |
| COPY | [Blocking reader or writer](Bulk-Transfer.md) | [Nonblocking reader or writer](Nonblocking-COPY.md) |

## Memory consumption

Streaming lets you process a query without keeping every row in memory.
**Chunk size limits rows per result.** Even single-row mode must accommodate a whole row, including any large text, binary values or arrays.

| Source of memory use | What to account for |
|---|---|
| Current result | Row count, field sizes and native result metadata |
| libpq buffers | Incoming data and how aggressively you read from the connection |
| Previous results | Distinct chunks that still have owners |
| Converted values | C++ objects, their allocations and any containers |
| Pending work | Data retained by queued tasks |
| [COPY transfers](Bulk-Transfer.md#memory-consumption-and-buffering) | Current row or raw chunk, encoded writer input and producer or consumer queues |
| Concurrent queries | Active streams and their connection buffers |

Once the query has been flushed, [pause input](Event-Loop.md#consumer-backpressure) when the consumer queue fills up to limit further buffering in libpq.

For a full chunk of 256 rows, the payload alone can vary considerably.

| Average payload per row | Payload per full chunk |
|---:|---:|
| 32 B | 8 KiB |
| 256 B | 64 KiB |
| 1 KiB | 256 KiB |
| 16 KiB | 4 MiB |
| 1 MiB | 256 MiB |

Use the sizes of the fields as returned by PostgreSQL. For example, hexadecimal `bytea` text uses two digits per byte plus a prefix.
Select only the columns you need and filter unnecessary rows in SQL.

### Keeping results alive

Process each chunk and release it before reading the next one when possible.
[Copying or moving a result](Result.md#copying-moving-and-assigning-results) shares the same native `PGresult`. The source remains an owner even after a move.
The last owner releases the storage. Saving every chunk in a container therefore keeps the entire result set in memory.

If a task needs only an identifier from a chunk of large documents, copy the identifier and release the chunk.
For a single non-null text column, compare these [conversion choices](#conversion).

| Expression | Storage and lifetime |
|---|---|
| `chunk.iter<std::string_view>()` | Each view borrows the text in the chunk. |
| `chunk.iter<std::string>()` | Each converted string owns its text and can be released after processing that row. |
| `chunk.as_container<std::vector<std::string_view>>()` | The vector stores views. The text still belongs to the chunk. |
| `chunk.as_container<std::vector<std::string>>()` | The vector stores independent copies of all the strings. |

Keep the original result alive and unchanged while using [borrowed values](Concepts.md#what-must-stay-alive), including views nested in containers or structs.

### Choosing a chunk size

For a large sequential scan, start with [chunk mode](Transaction.md#streaming-query-results).
Smaller chunks can deliver the first rows sooner and reduce work per event-loop turn when you process a chunk at a time.
Larger chunks produce fewer result objects and can reduce per-result overhead.

1. Measure typical and unusually large rows using representative data.
2. Budget for [concurrent streams](#concurrent-streams), retained chunks and converted values.
3. Compare several sizes. The [streaming example](../example/streaming/main.cpp) uses 256 rows. For a similar workload, try 64, 256 and 1,024 rows. Include single-row mode if individual rows are large or first-row latency matters.
4. Measure peak memory, time to the first row and total processing time. Choose the size that best meets your application's limits.

If the first row still arrives late, check the query plan. PostgreSQL may need to sort or aggregate much of the input before it can return any rows.

### Concurrent streams

Estimate the payload of full chunks held at the same time, including the chunk each stream is processing.

```text
retained payload ≈ active streams × chunks held per stream
                   × rows per chunk × average payload per row
```

For example, 16 streams holding four chunks each, with 256 rows per chunk and 1 KiB per row, retain about 16 MiB of payload.
Count each distinct chunk once, even if several tasks share it.
A [pool limit](Connection-Pool.md#connection-limits) bounds concurrent checkouts. Queued tasks can keep results long after the connections return to the pool.

### Measuring memory consumption

Include `<libpq-fe.h>` and use [native result access](Result.md#native-result-access) on a named `tao::pq::result` such as `chunk`.

```c++
const auto bytes =
   PQresultMemorySize( chunk.underlying_raw_ptr() );
```

| Measurement | What it tells you |
|---|---|
| `chunk.size()` | Number of rows |
| Sum of [`field.size()`](Result.md#fields) across those rows | Payload bytes in the returned fields |
| [`PQresultMemorySize()`➚](https://www.postgresql.org/docs/17/libpq-misc.html#LIBPQ-PQRESULTMEMORYSIZE) | Bytes libpq requested for this native result, including its metadata |
| Allocation profiler | Where the application allocates and retains memory |
| Peak process memory | Overall memory use at its highest point during the run |

The native result measurement excludes connection buffers and separate C++ allocations such as converted strings.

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
To reduce waits between executions, prepare the statement before entering [pipeline mode](#pipeline-mode), then pass its identifier and each set of parameters to `send()`.

If a [pool initializer](Connection-Pool.md#initializing-new-connections) prepares a statement named `insert_user`, you can pass [`"insert_user"_prepared`](Statement.md#prepared-statements) at the call site.
The compiler validates the name. Even in a loop, `execute()` and `send()` use the literal directly without copying or allocating storage for the name.

## Building Dynamic Parameter Lists

| When building a parameter list | What to do |
|---|---|
| Values are available together | Pass them to one constructor, `bind()` or `reset()` call. |
| The batch size is known only at runtime | Use [`bind_range()`](Statement.md#binding-a-range). A sized range lets taoPQ reserve space up front. |
| The same combination is submitted repeatedly | Bind it into one list. Pass that list as the only parameter argument so `execute()` and `send()` can reuse its arrays. |

### Allocation and complexity

An empty [dynamic parameter list](Statement.md#dynamic-parameters) needs no heap allocation. Its arrays grow as you bind values.

Appending one position with `bind()` or `bind_placeholder()` takes amortized constant time for the parameter arrays.
Growing the arrays can take linear time in the number of positions already bound. The captured values stay in place.
Starting with an empty list, the total work on the arrays is linear in the number of positions appended individually.
Appending only empty lists allocates nothing and takes time proportional to the number of input lists.
After a failed append, the list keeps its original bindings but can retain extra array capacity. Call `reset()` to clear the list and release its arrays.

For an unsized range the arrays grow during traversal.
Converting values, traversing inputs and generating SQL have their own costs.

Copying a list or calling `reset(other)` takes linear time in the number of source positions, plus the cost of releasing any old bindings.
Copies share the captured values. Moving a list transfers its arrays in constant time, plus any cleanup of the destination.

Submitting [several lists or a mix of lists and ordinary arguments](Statement.md#combining-input-lists) can allocate temporary storage for the combined parameter arrays.
taoPQ borrows the lists’ encoded values and reads ordinary arguments from their traits without creating separate owners.
Conversions such as encoding an array or copying a `std::string_view` can still allocate.

## Bulk Transfer

For large imports and exports, [compare COPY with SQL statements, pipelines and streaming](Bulk-Transfer.md#choosing-a-bulk-transfer-strategy).
COPY avoids a separate round trip per row. Typed transfer still converts each field.
The [synchronous writer](Bulk-Transfer.md#what-the-flush-limit-controls) periodically flushes output and reuses a buffer large enough for a whole encoded row.
If you already have COPY data in the correct format, [`insert_raw()`](Bulk-Transfer.md#writing-raw-data) can send it in smaller pieces, even within a field.

Measure total time, rows and bytes per second, peak application memory and time to the first usable row. Include serialization, conversion and any required post-processing.
Compare equivalent transaction boundaries and wait for final completion, including commit. Comparing one COPY transaction with individually committed inserts also measures the cost of those commits.

Check transaction duration and the work needed to recover from a failed batch. Row width, indexes, constraints and network latency can all change which strategy works best.

## Pipeline Mode

Pipelining can improve throughput for many small commands when network latency accounts for much of the time between submissions.
PostgreSQL executes the commands in order on one connection. If a command fails, it skips later commands until the next [synchronization marker](Pipeline.md#consuming-synchronization-markers).

Decide [which changes must commit together](Pipeline.md#transactions-and-synchronization) before tuning how often you call `sync()`. Outside an explicit transaction, changing that frequency can change transaction boundaries as well as performance.

Tune [commands per group and groups outstanding](Pipeline.md#tuning-the-limits) separately. You can overlap more groups without changing which commands commit together.

Compare ordinary and pipelined execution with representative data and network conditions. Measure total time, throughput, peak memory and how soon individual results become available.
If one SQL statement can process the whole set, include it in the comparison. For inserts, consider a [multi-row `INSERT`](Statement.md#inserting-several-rows) or [COPY](#bulk-transfer).
See [Choosing pipeline mode](Pipeline.md#choosing-pipeline-mode) for alternatives and trade-offs.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
