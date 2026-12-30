# Pipeline Mode

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A pipeline lets you submit several SQL commands on one connection without waiting for each response before sending the next command.
This can improve throughput when network waits account for much of the total time. PostgreSQL still executes the commands in order.

[Choose an approach](#choosing-pipeline-mode) · [Run a small batch](#running-a-small-batch) · [Operations](#operations) · [Ownership](#pipeline-ownership) · [Synchronization](#consuming-synchronization-markers) · [Flush requests](#pipeline-flush-requests)

## Choosing pipeline mode

Consider a pipeline when you know several commands and their parameters in advance and can process the responses in submission order.

| What you need | Where to start |
|---|---|
| Wait for one statement | [`execute()`](Statement.md#execute) |
| Run one statement in an event loop | [`execute_start()`](Event-Loop.md#running-one-statement) |
| Process a large result incrementally | [`stream_start()`](Event-Loop.md#streaming-a-query) or [manual streaming](Transaction.md#streaming-query-results) |
| Reduce waits between commands | [Pipeline mode](#running-a-small-batch) |
| Make several changes atomically | An [explicit transaction](Transaction.md#creating-transactions), optionally with a pipeline |
| Run commands concurrently | [Separate connections](Connection-Pool.md#borrowing-connections) |
| Repeat a statement with different parameters | A [prepared statement](Prepared-Statements.md#executing-by-name), optionally with a pipeline |
| Insert several rows together | A [multi-row `INSERT`](Statement.md#inserting-several-rows) |
| Transfer tabular data in bulk | [COPY](Bulk-Transfer.md) |

**What pipelining saves.** In this example, the application sends all three commands before reading the first result. Responses can arrive while it is still sending commands.

```text
Ordinary    send A → read A → send B → read B → send C → read C
Pipeline    send A → send B → send C → sync
            read A → read B → read C → consume sync
```

**When pipelining helps less.** A later command can use changes made by an earlier one. If your application needs a [returned value](#pipeline-flush-requests) to construct the next command, it still has to wait.
Consider whether one SQL statement can do the work instead.

Expect less benefit when SQL execution or data transfer dominates. You can [stream results within a pipeline](#operations) to limit how many rows you hold at once.

> [!IMPORTANT]
> - Match [command results](Transaction.md#operations-shared-with-pipelines) to requests in submission order.
> - Choose [synchronization points](#consuming-synchronization-markers) deliberately. They affect implicit transaction boundaries and error recovery.
> - [Limit outstanding work](Event-Loop.md#consumer-backpressure) when submitting large batches.
> - Read every result and synchronization marker before [leaving pipeline mode](#finishing-a-pipeline).

## Running a small batch

Start with an [idle connection](Connection.md#creating-a-connection). This example reads `42` and `43` in submission order.

For a small group of independent queries, keep the results until you have consumed the marker and left pipeline mode.
Then even a [conversion failure](Error-Handling.md#result-errors) leaves the connection ready for the next command.

<!-- source: test/integration/pipeline_mode.cpp -->
```c++
const auto pipeline = connection->pipeline();
pipeline->send( "SELECT $1", 42 );
pipeline->send( "SELECT $1", 43 );
pipeline->sync();

const auto first_result = pipeline->get_result();
const auto second_result = pipeline->get_result();
pipeline->consume_sync();
pipeline->finish();

const auto first = first_result.as< int >();
const auto second = second_result.as< int >();
```

Each retained result keeps its rows in memory. For larger transfers, use smaller groups with a sync after each group.
If a [slow consumer](Event-Loop.md#consumer-backpressure) falls behind, limit how many groups you submit ahead of it. A sync marker alone does not bound outstanding work.
While output remains buffered, [service both reads and writes](Event-Loop.md#driving-a-query) so PostgreSQL can send responses while it receives commands.

If you process results as they arrive, a conversion or callback can throw with work still pending.
To resume ordinary queries, consume all pending results, including [skipped commands and synchronization markers](#consuming-synchronization-markers), then leave pipeline mode.
If you cannot complete recovery, close the connection.
For writes, establish the [transaction outcome](Error-Handling.md#transaction-outcomes) before retrying.

## Operations

A managed `pipeline` shares [query operations](Transaction.md#operations-shared-with-pipelines) with transactions.
It also provides four `void` operations for pipeline control. The manual equivalents use a connection `c` and its current transaction `tr`.

| Managed operation | Manual equivalent | Effect |
|---|---|---|
| [`sync()`](#consuming-synchronization-markers) | `c->pipeline_sync()` | Queue a marker for later consumption. |
| [`send_flush_request()`](#pipeline-flush-requests) | `c->send_flush_request()` | Request buffered responses within the group. |
| [`consume_sync()`](#consuming-synchronization-markers) | `tr->consume_pipeline_sync()` | Wait for and consume the next due marker. |
| [`finish()`](#finishing-a-pipeline) | `c->exit_pipeline_mode()` | Leave after consuming all results and markers. |

For a nonblocking loop, use [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) for both commands and markers and [drive client output](Event-Loop.md#driving-a-query).

See the [pipeline recovery example](Error-Handling.md#recovery-examples) for a failed command followed by a skipped command.

In pipeline mode, `execute()` throws `std::logic_error` before submitting a statement. Use `send()` to queue commands.

Use `connection->pipeline()` to open a pipeline directly or `tr->pipeline()` to open one within an existing transaction. Queue commands with `send()`, then call `sync()` to send a synchronization point and flush the queued commands. Read each result in send order. At each synchronization point, either call `consume_sync()` or read the marker with `get_result()`, which returns a result with status `tao::pq::result_status::pipeline_sync`.

Select single-row or chunked mode separately for each pipelined query. For the first query, call `pipeline->set_single_row_mode()` or `pipeline->set_chunk_mode(rows)` before reading results. For the next query, call it immediately after reading the previous query's final result (the empty result in single-row mode). If a synchronization point separates the queries, consume the sync marker first. Do this before checking `is_busy()` or reading any more input.

## Pipeline ownership

```c++
// connection
[[nodiscard]] auto pipeline() -> std::shared_ptr< pq::pipeline >;
```

[`tr->pipeline()`](Transaction.md#opening-a-pipeline) opens a managed pipeline on the current transaction. For [manual control](#pipeline-ownership), use these connection methods.

```c++
void enter_pipeline_mode();
void exit_pipeline_mode();
```

Choose one way to enter and leave pipeline mode on a connection.

| Ownership | Enter | Leave |
|---|---|---|
| Managed | `connection->pipeline()` or `tr->pipeline()` | `pipeline->finish()` |
| Manual | `connection->enter_pipeline_mode()` | `connection->exit_pipeline_mode()` |

A managed pipeline keeps its parent transaction alive and temporarily takes its place for sending and reading commands.
While it is active, manual entry and exit throw `std::logic_error`. Opening another managed pipeline while either kind of pipeline is active also throws `std::logic_error`.
Repeated manual entry leaves the current manual pipeline unchanged. Manual exit when mode is already off has no effect.
These rules also apply while recovering from a failed command.
Entering or leaving pipeline mode on a closed connection, or a failure of the corresponding libpq call, raises `tao::pq::connection_error`.

In manual mode the connection owns the queue. Use the current transaction to submit commands and read results.
If a send or read throws, releasing the direct transaction alone does not exit manual pipeline mode.
Follow the [recovery rules](#consuming-synchronization-markers) or close the connection. Here is the same successful sequence with manual ownership.

<!-- source: test/integration/pipeline_mode.cpp -->
```c++
const auto tr = connection->direct();
connection->enter_pipeline_mode();
tr->send( "SELECT $1", 42 );
tr->send( "SELECT $1", 43 );
connection->pipeline_sync();

const auto first_result = tr->get_result();
const auto second_result = tr->get_result();
tr->consume_pipeline_sync();
connection->exit_pipeline_mode();
tr->commit();

const auto first = first_result.as< int >();
const auto second = second_result.as< int >();
```

`connection->pipeline_sync()` and `connection->send_flush_request()` work with either owner.
For a managed pipeline, keep the pipeline object alive [throughout both calls](Callbacks.md#lifetime-during-calls), including callbacks.
Outside pipeline mode both throw `std::logic_error`. Pipeline operations on a closed connection throw `tao::pq::connection_error`.

## Consuming synchronization markers

```c++
// pipeline
void sync();
void consume_sync();

// connection
void pipeline_sync();

// transaction
void consume_pipeline_sync();
```

Each successful `sync()` or `pipeline_sync()` queues one marker, even for an empty group.
Read every command result before consuming its marker, including the final empty result of a successful single-row or chunked query.
You can mix `get_result()` and [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) to read commands and markers in order.
Reading a `result_status::pipeline_sync` result consumes that marker.

`consume_sync()` and `consume_pipeline_sync()` wait for the next marker only when it is due.
Calling them outside pipeline mode, with no marker queued, or with an unread command before the marker throws `std::logic_error`.
The check happens before reading input, polling or applying a deadline. Even with an expired deadline, the rejection leaves the connection and pending results intact.
Read the outstanding results or send the missing sync before retrying. Normal [deadlines](Connection.md#timeouts) apply to the next valid blocking read.

taoPQ tracks one command count per outstanding marker and one for the open group.
If allocating a marker fails, `std::bad_alloc` propagates before submission. The group remains open and you can retry the sync.
If libpq fails while sending the sync, taoPQ closes the connection and throws `tao::pq::connection_error` because it cannot confirm the marker's position.

If a statement fails, its `get_result()` call throws. Later commands skipped before the next synchronization point return `result_status::pipeline_aborted`. Consume those results and the synchronization result as well. Call `finish()` only after consuming all queued results and synchronization points. For a pipeline opened within an explicit transaction, finish the pipeline before committing or rolling back the transaction. See [PostgreSQL's pipeline documentation➚](https://www.postgresql.org/docs/14/libpq-pipeline-mode.html).

An implicit transaction can fail at synchronization even if every statement returned a successful result.
For example, a deferred unique constraint can cause `consume_sync()` or `get_result()` to throw `tao::pq::unique_violation` after the last statement result.
**The synchronization marker remains pending.** Call `consume_sync()` again or read the marker with `get_result()` before processing the next group.
The same rule applies to `consume_pipeline_sync()` when managing pipeline mode manually.

### Finishing a pipeline

```c++
void finish();
```

If results or markers are pending, `finish()` or manual `exit_pipeline_mode()` throws `std::logic_error` and leaves the pipeline active. Consume the remaining results and synchronization points, then retry. Once `finish()` succeeds, further calls to it have no effect.

The pipeline destructor attempts to exit pipeline mode without sending a synchronization point. If it cannot exit, it closes the connection.
Keep an explicit database transaction alive until after `finish()`. With `connection->transaction()->pipeline()`, the pipeline owns the only reference to its parent, so finishing or destroying it [closes the connection](Transaction.md#transaction-destruction) to avoid waiting for rollback.

## Opening a pipeline after streaming

After using single-row or chunked mode **outside a pipeline**, [finish the stream](Transaction.md#stopping-a-stream-early) and complete a regular query on the same connection before opening a pipeline.
Even after you read the entire stream, libpq can carry the streaming mode into the first pipelined query and split its result into several parts.
taoPQ enforces this rule on all supported libpq versions, including when a streamed query ends with an error.

While results are pending, pipeline entry throws `std::logic_error`. Once the stream is complete, `tr->pipeline()`, `connection->pipeline()` and `connection->enter_pipeline_mode()` throw `std::logic_error` if the streaming mode remains set.
Rejection leaves the connection, current transaction and pending results unchanged. taoPQ sends no SQL and does not wait for socket readiness.

Any regular query you already need can clear the setting. For example, after reading the final stream result, you can use the same transaction synchronously.

```c++
tr->execute( "SELECT 1" );
const auto pl = tr->pipeline();
```

In an event loop, submit the regular query once and use the [query readiness callback](Event-Loop.md#driving-a-query) to finish it.

```c++
tr->send( "SELECT 1" );

auto open_pipeline =
   [ tr ]( bool readable, bool& watch_write )
      -> std::shared_ptr< tao::pq::pipeline > {
      if( advance( *tr, readable, watch_write ) ) {
         return tr->pipeline();
      }
      return nullptr;
   };
```

Call `open_pipeline(false, watch_write)` immediately, then retry on socket readiness until it returns a pipeline. Keep the transaction and pipeline alive across callbacks.
If the stream failed inside a database transaction, [roll back](Transaction.md#aborting-a-transaction) the failed transaction or savepoint before issuing more queries.

## Pipeline flush requests

```c++
// pipeline and connection
void send_flush_request();
```

Use `pipeline::send_flush_request()` to read intermediate results without ending the current group of commands.
The second command below depends on the first value, so the first conversion must happen while the group is open.
If that conversion fails, send a sync and consume it before finishing, or close the connection.

```c++
const auto pl = connection->pipeline();
pl->send( "SELECT $1", 1 );
pl->send_flush_request();
const auto first = pl->get_result().as< int >();

pl->send( "SELECT $1 + 1", first );
pl->sync();

const auto second_result = pl->get_result();
pl->consume_sync();
pl->finish();

const auto second = second_result.as< int >();
```

| Operation | Effect |
|---|---|
| `connection::try_flush()` | Attempts to write buffered client output to the socket. Returns `true` when the client output buffer is empty and `false` while output remains. |
| `pipeline::send_flush_request()` | Queues a request for the server to send buffered results. |
| `pipeline::sync()` | Establishes a synchronization point and flushes queued commands. |

With manual pipeline management, use `connection::send_flush_request()`.
[libpq](https://www.postgresql.org/docs/17/libpq-pipeline-mode.html) can buffer the request itself. `get_result()` drives the client flush and waits using the regular timeout. In a custom event loop, drive `connection::try_flush()` as usual.
A flush request has no result of its own. It neither commits an implicit transaction nor recovers an aborted pipeline.
Always send and consume a synchronization point before finishing the group, even after reading the last query result.
If you call `finish()` or `exit_pipeline_mode()` with commands sent since the last sync, taoPQ throws `std::logic_error` and leaves the pipeline active.
You can still synchronize, consume pending results and finish. Abandoning an unsynchronized pipeline closes its connection so the next borrower cannot inherit unfinished work.

Calling either flush-request method outside pipeline mode, on a finished pipeline or during notice or notification delivery throws `std::logic_error`.
A closed connection or failed native request raises `tao::pq::connection_error`.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
