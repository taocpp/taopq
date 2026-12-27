# Performance

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Measure the complete operation, including conversion, network waits and server execution. For large results, compare peak memory and time to the first row as well as total time.
The choices below depend on the workload.

## Reuse Connections

Opening a new connection to the database server typically consists of several time-consuming steps (network round-trips, authentication, TLS negotiation).
If your application performs many short-lived operations, this overhead can dominate the runtime.

* Keep connections open and reuse them instead of opening a new one for every statement.
* For concurrent workloads, use a [connection pool](Connection-Pool.md).
  Pools keep a set of active connections alive and hand them out on demand, so the cost of opening a connection is amortized over many operations instead of being paid on each one.

## Use Prepared Statements

When a statement is executed repeatedly with different parameters, [prepared statements](Statement.md#prepared-statements) can reduce repeated work. Measure the cost of preparation over the lifetime of a session.

* The server can reuse parse analysis. PostgreSQL can reuse a generic plan or plan an execution using its parameter values. See [PostgreSQL's `PREPARE` documentation➚](https://www.postgresql.org/docs/current/sql-prepare.html).
* Each execution sends the prepared statement name and parameter values, so the SQL text only needs to be sent when preparing the statement.

```c++
const auto insert_user = conn->prepare( "insert_user", "INSERT INTO users ( name, age ) VALUES ( $1, $2 )" );

conn->execute( insert_user, "Morgan", 42 );
conn->execute( insert_user, "Tom", 41 );
```

Each `execute()` still waits for a response and commits independently here.
Use a [transaction](Transaction.md#creating-transactions) when the writes must succeed together.
For a batch, consider a [multi-row insert](Statement.md#binding-and-generating-placeholders) or [COPY](#bulk-transfer).
For independent commands, [pipeline mode](#pipeline-mode) can reduce waits.

## Building Dynamic Parameter Lists

The capacity of a [dynamic parameter list](Statement.md#dynamic-parameters) limits the number of SQL positions.
It does not determine the size of the C++ object. An empty list needs no heap allocation.
Copying a list takes constant time, and sending a single list reuses its arrays without copying the bindings.

Appending only empty lists reuses the current snapshot. The work depends only on the number of input lists, regardless of how many positions are already bound.
Each append that adds positions builds fresh arrays for libpq and copies the ownership handles for the existing bindings.
The captured values themselves stay in place. Building a list one position at a time therefore takes quadratic time.
When the values are available together, pass them to one constructor, `bind()` or `reset()` call.
For a runtime-sized batch, use [`bind_range()`](Statement.md#binding-a-range) once instead of calling `bind()` in a loop.
It copies the existing metadata once and captures each new element once. A sized range allows taoPQ to reserve space for all positions up front.
For an unsized range the arrays grow during traversal. In both cases the work on the arrays is linear in the final number of positions.
Converting elements, traversing the input and generating SQL have their own costs.
For repeated execution with the same values, reuse the finished list.

## Bulk Transfer

For loading or downloading large amounts of data row by row, use [bulk transfer](Bulk-Transfer.md) via `table_writer` and `table_reader`.
COPY avoids a separate round trip per row. Typed transfer still converts each field.
The [synchronous writer](Bulk-Transfer.md#writing-rows) periodically flushes output and reuses a buffer large enough for a whole encoded row.
If you already have COPY data in the correct format, [`insert_raw()`](Bulk-Transfer.md#writing-raw-data) can send it in smaller pieces, even within a field.

## Pipeline Mode

When many independent requests can be sent without waiting for each response, a pipeline reduces the time spent waiting on separate network round trips. See [Pipeline Mode](Pipeline.md#pipeline-mode) for the order in which to send commands and consume their results.

## Type Conversion

Use [`rows.iter<T>()`](Result.md#typed-iteration) to convert only the rows you access. Reading the same row again repeats the conversion.
If you need every value several times, [`rows.vector<T>()`](Result.md#container-conversions) converts each row once and stores the values in a separate vector.
Both operate on rows already in memory. To limit the number of rows per result, use [streaming](Transaction.md#streaming-query-results).

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
