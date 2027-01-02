# Pipeline Mode

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A pipeline lets you submit several SQL commands on one connection without waiting for each response before sending the next command.
This can improve throughput when network waits account for much of the total time. PostgreSQL still executes the commands in order.

[Choose an approach](#choosing-pipeline-mode) · [Run a small batch](#running-a-small-batch) · [Transaction boundaries](#transactions-and-synchronization) · [Match results](#matching-results-to-commands) · [Bound work](#bounding-outstanding-work) · [Recover](#recovering-from-failures) · [Operations](#operations) · [Ownership](#pipeline-ownership) · [Synchronization](#consuming-synchronization-markers) · [Flush requests](#pipeline-flush-requests)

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
| Transfer tabular data in bulk | [COPY](Bulk-Transfer.md#choosing-a-bulk-transfer-strategy) |

**What pipelining saves.** In this example, the application sends all three commands before reading the first result. Responses can arrive while it is still sending commands.

```text
Ordinary    send A → read A → send B → read B → send C → read C
Pipeline    send A → send B → send C → sync
            read A → read B → read C → consume sync
```

**When pipelining helps less.** A later command can use changes made by an earlier one. If your application needs a [returned value](#pipeline-flush-requests) to construct the next command, it still has to wait.
Consider whether one SQL statement can do the work instead.

Expect less benefit when SQL execution or data transfer dominates. You can [stream results within a pipeline](#selecting-chunk-mode) to limit how many rows you hold at once.

> [!IMPORTANT]
> - Match [command results](#matching-results-to-commands) to requests in submission order.
> - Choose [synchronization points](#transactions-and-synchronization) deliberately. They affect implicit transaction boundaries and error recovery.
> - [Limit outstanding work](#bounding-outstanding-work) when submitting large batches.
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

Each retained result keeps its rows in memory. For larger batches, [bound outstanding work](#bounding-outstanding-work) and [service both reads and writes](#backpressure-in-an-event-loop) while output is pending.

If processing fails with responses pending, [recover the pipeline](#recovering-from-failures) before reusing the connection.

## Transactions and synchronization

A **synchronization group** contains the commands you submit from pipeline entry or the previous `sync()` up to the next `sync()`.
You can submit several groups before reading any responses. Each `sync()` requests a synchronization point. When PostgreSQL reaches that point, libpq reports a synchronization marker.

**Outside an explicit transaction, each group normally runs in its own implicit transaction.** Inside an explicit transaction, groups share the transaction until you commit or roll it back.

```text
One implicit transaction       [ A B C sync ]
Three implicit transactions    [ A sync ] [ B sync ] [ C sync ]
One explicit transaction       [ BEGIN  A sync  B sync  C sync  COMMIT ]
```

Brackets show transaction boundaries for ordinary transactional SQL. Use [transaction handles](Transaction.md#creating-transactions) for `BEGIN` and `COMMIT` outside the pipeline.
Some commands have special rules. For example, a successful `CREATE DATABASE` forces an immediate commit. See [PostgreSQL’s extended query protocol➚](https://www.postgresql.org/docs/18/protocol-flow.html#PROTOCOL-FLOW-PIPELINING).

| What you need | How to submit the commands |
|---|---|
| Commit each statement independently | Outside an explicit transaction, call `sync()` after each statement. You can still send the next one immediately. |
| Commit several statements together | Put them in one implicit group and submit the whole group before calling `sync()`. |
| Commit several groups together | [Open an explicit transaction](#using-an-explicit-transaction) before entering pipeline mode. |
| Inspect results before deciding whether to commit | Use an explicit transaction and keep its handle until you decide. |
| Read intermediate results without ending the group | Call [`send_flush_request()`](#pipeline-flush-requests). |

> [!WARNING]
> **Use an explicit transaction if a partially submitted batch must never commit.** If local validation or parameter conversion rejects B after you submit A, B never reaches PostgreSQL.
> Synchronizing the open implicit group can commit A alone. This is why the [pipeline destructor](#finishing-a-pipeline) never sends a sync.

### When a command fails

Suppose A and C are valid inserts and PostgreSQL rejects B during execution. Assume no other failures or intervening savepoints.

| Commands in submission order | A | B | C |
|---|---|---|---|
| Implicit `A B C sync` | Rolled back | Failed | Skipped |
| Implicit `A sync B C sync` | Committed | Failed | Skipped |
| Implicit `A sync B sync C sync` | Committed | Failed | Commits in its own group |
| Explicit `A B C sync` | Will roll back | Failed | Skipped |
| Explicit `A sync B sync C sync` | Will roll back | Failed | Rejected in the failed transaction |

Reading B’s response with `get_result()` or `try_get_result()` raises a SQL exception. PostgreSQL skips commands after B until the next synchronization point. Each skipped command yields `result_status::pipeline_aborted`.
**Synchronization resumes command processing but leaves a failed explicit transaction in error.** In the last row, reading C’s response throws `tao::pq::in_failed_sql_transaction` (SQLSTATE `25P02`).
Finish the pipeline before [rolling back the transaction or savepoint](Error-Handling.md#recovering-a-transaction-or-savepoint). See [PostgreSQL’s pipeline error handling➚](https://www.postgresql.org/docs/18/libpq-pipeline-mode.html#LIBPQ-PIPELINE-ERRORS).

### What confirms a commit

| Observation | What you know |
|---|---|
| `send()` returns | libpq accepted the command for submission. |
| `connection->try_flush()` returns `true` | The client output buffer is empty. |
| `send_flush_request()` returns | libpq queued a request for the server to send buffered responses. |
| `sync()` returns | libpq accepted a synchronization point. The server may still be working. |
| A command returns `command_ok` or `tuples_ok` | The command succeeded. Its transaction can still fail. |
| You consume a synchronization marker | The server reached the end of the group, even if the group failed. |
| `finish()` returns | You have left pipeline mode. A [retained parent transaction](#finishing-a-pipeline) remains open. |
| A top-level database transaction’s `commit()` succeeds | PostgreSQL confirmed the commit. |

> [!IMPORTANT]
> **A successful command result alone does not confirm a commit.** For an implicit group, check every response through the marker for errors.
> For an explicit transaction, finish the pipeline and [commit separately](Transaction.md#top-level-commit-outcomes). If the connection fails before an implicit group is confirmed, [reconcile its writes](Error-Handling.md#reconciling-an-uncertain-write) before replay.

### Deferred errors at synchronization

If two inserts violate a deferred unique constraint, PostgreSQL can reject the implicit transaction after both inserts appear to succeed.

```text
First INSERT     → command_ok
Second INSERT    → command_ok
Implicit commit  → unique_violation
Next read        → pipeline_sync
```

When `consume_sync()`, `get_result()` or `try_get_result()` reports a deferred SQL error such as `tao::pq::unique_violation` at implicit commit, **the marker remains pending**.
[Consume it](#consuming-synchronization-markers) before processing the next group. In an explicit transaction, a constraint that remains deferred can fail at `commit()` after the pipeline has finished.

### Using an explicit transaction

Keep the transaction handle alive while the pipeline owns command access. For two writes A and B in separate groups, follow this sequence on success.

```text
Open       tr = connection->transaction()
           pl = tr->pipeline()

Submit     pl->send(A)        → pl->sync()
           pl->send(B)        → pl->sync()

Read       pl->get_result()   → pl->consume_sync()
           pl->get_result()   → pl->consume_sync()

Finish     pl->finish()       → tr->commit()
```

Here the application submits both groups before the first read. After `finish()`, it can still choose `tr->rollback()` instead of committing.

## Matching results to commands

taoPQ tracks outstanding commands and synchronization markers. Your application matches responses to requests in submission order.
**One command can produce several results.** Keep the current request until its terminal response arrives. taoPQ consumes libpq’s result separators for you.

### Tracking submissions

For a fixed batch, read the responses in the order shown in [Running a small batch](#running-a-small-batch).
For a changing workload, a first-in, first-out queue can track requests and markers.

| Submission | What to add to the queue |
|---|---|
| `send()` succeeds | One command |
| `sync()` succeeds | One marker, even for an empty group |
| `send_flush_request()` or `connection->try_flush()` returns | Nothing |
| Local validation or parameter conversion fails before submission | Nothing for the rejected command. Earlier submissions still count. |

Reserve any storage needed to record a request or marker before submitting it. Otherwise, an allocation failure can leave you with an outstanding response and no record of its owner.
For custom parameters, [cleanup must never throw](Parameter-Type-Conversion.md#parameter-cleanup). It can run after libpq accepts a command and before `send()` returns.
If a native submission fails and you cannot establish what was queued, stop matching responses and [check the connection](Error-Handling.md#can-i-reuse-the-connection).

### Recognizing command completion

Use the same rules for `get_result()` and `try_get_result()`. Inspect the [result status](Result.md#result-status) even when there are no rows.

| Observation | Advance past command? | Advance past marker? |
|---|---|---|
| `std::nullopt` from `try_get_result()` | No | No |
| `tuples_chunk` | No | No |
| `tuples_ok`, including an empty result | Yes | No |
| `command_ok` | Yes | No |
| `tao::pq::error` for an empty query | Yes | No |
| SQL exception completing a statement | Yes | No |
| `pipeline_aborted` | Yes, record the command as skipped | No |
| [Deferred SQL error at synchronization](#deferred-errors-at-synchronization) | No | No |
| `pipeline_sync` or a successful `consume_sync()` | No | Yes |

The exception rows assume a complete server response on a usable connection.
Advancing past a command means its response is complete. Its [transaction can still fail](#what-confirms-a-commit).
Consuming a marker ends the group and leaves an explicit transaction open. Read each marker only once.

For example, `pl->send( "" )` queues an empty query. Reading its response throws `tao::pq::error` and consumes one command. Later commands in the same group can still execute.
The exception type alone does not identify an empty query. If you cannot match an error to a response, [close the connection](#choosing-a-recovery-action).

### Worked example

In [`check_groups()`](../test/integration/pipeline_mode.cpp), the application prepares A and calls `pl->set_chunk_mode( { .rows_per_chunk = 2 } )` for this run.
Two consecutive syncs put an empty group between A and B. B fails, C is skipped and D runs in a new implicit transaction.

```text
A = SELECT generate_series(1, 3)     B = SELECT 1 / 0
C = SELECT 0                         D = SELECT 42

Submission order    A → sync → sync → B → C → sync → D → sync
```

The application sends the last sync after read 8. Rejected calls to `consume_sync()` leave the sequence unchanged.

| Read | Response | For | Next expected |
|---|---|---|---|
| 1 | `tuples_chunk` with 1 and 2 | A | A |
| 2 | `tuples_chunk` with 3 | A | A |
| 3 | Empty `tuples_ok` | A | First marker |
| 4 | `consume_sync()` succeeds | Group 1 | Second marker |
| 5 | `pipeline_sync` | Group 2 | B |
| 6 | `division_by_zero` exception | B | C |
| 7 | `pipeline_aborted` | C | Third marker |
| 8 | `consume_sync()` succeeds | Group 3 | D |
| 9 | `tuples_ok` with 42 | D | Fourth marker |
| 10 | `consume_sync()` succeeds | Group 4 | Nothing |

All commands and markers have been consumed. You can now call [`finish()`](#finishing-a-pipeline).

<a id="selecting-streaming-modes"></a>

### Selecting chunk mode

Select [chunk mode](Transaction.md#streaming-query-results) separately for each pipelined query. The setting applies to the **next command to read**, even if you have already sent later commands.

1. Submit the commands and synchronization points.
2. For a streamed first query, call `pl->set_chunk_mode( { .rows_per_chunk = rows } )` before checking `is_busy()` or reading input.
3. Read through the terminal response. A short chunk can still be followed by a SQL error.
4. Consume any intervening markers. Selecting chunk mode while a marker is due throws `std::logic_error` and leaves the marker pending.
5. If the next query should stream, select chunk mode now, before checking `is_busy()` or reading more input.

After a statement error, read each `pipeline_aborted` result up to the next marker **without selecting chunk mode**.
libpq already has the skipped response ready. If you call `set_chunk_mode()`, taoPQ throws `tao::pq::error` and the skipped response remains pending.
Resume mode selection after consuming the marker.

For example, A can deliver two chunks of 256 rows, B an ordinary result and C two chunks of one row each (`.rows_per_chunk = 1`).

```text
A      tuples_chunk → tuples_chunk → tuples_ok
B      tuples_ok
sync   pipeline_sync
C      tuples_chunk → tuples_chunk → tuples_ok
sync   pipeline_sync
```

### Exceptions and result processing

**Record each response before converting values or calling application code.**
If conversion throws in `pl->get_result().as<int>()`, repeating the expression would try to read the next result.
Instead, save the result with `const auto r = pl->get_result();`, record its status and then call `r.as<int>()`. You can retry conversion on the same result.

If processing a row or chunk throws, that result has been delivered. The terminal response is still due.
For SQL errors, distinguish [a failed command from an error at a marker](#recognizing-command-completion).

Do not assume that a failed read always leaves the same result pending. For example, `std::bad_alloc` can occur while constructing a public result after taoPQ has consumed the native response.

### Nonblocking retrieval

Call `try_get_result()` only while you expect a command response or marker.

| Observation | Next step |
|---|---|
| `std::nullopt` | Keep the current request or marker and [drive socket I/O](Event-Loop.md#driving-a-query). |
| An engaged optional, even with zero rows | Apply the [completion rules](#recognizing-command-completion). If more responses are due, check buffered input before waiting. |
| No outstanding command or marker | Stop reading. Another call on the open pipeline throws `std::logic_error`. |

Guard each read with [`has_pending_result()`](Transaction.md#pending-results) to stop after the last response.
Here `process` matches each result to the next command or marker.

```c++
while( pl->has_pending_result() ) {
   const auto result = pl->try_get_result();
   if( !result ) {
      break;  // Resume after driving socket I/O.
   }
   process( *result );
}
```

Even when no response is pending, check whether the group [needs a sync](#consuming-synchronization-markers) before finishing.

## Bounding outstanding work

**Stop submitting new SQL commands when you reach a limit.** Keep processing responses and resume submission only when both the pipeline and the downstream consumer have room.
taoPQ tracks pending commands and markers. Your application decides how far ahead to submit. Calling `sync()` alone places no limit on outstanding work.

### Choosing a submission strategy

Start with **one bounded group at a time**. You still avoid waiting for each command before sending the next. Add overlap if measurements show that waiting between groups limits throughput.

| Strategy | When to submit more |
|---|---|
| One group at a time | Read all responses through the group's marker before starting the next group. |
| Several bounded groups | Keep a limited number of groups outstanding. Replenish them as you consume markers. |
| Sliding command window | For continuous work or a long group, replace completed commands up to a fixed limit. Track synchronization points separately. |

### Running two groups at a time

The [pipeline example](../example/pipeline/main.cpp) inserts three groups of IDs into a temporary table with a primary key.
[Build and run it](../example/README.md#pipeline-recovery) to see which inserts survive a duplicate in the middle group.

`send_group()` sends one parameterized `INSERT` per ID and calls `sync()`.
For a successful group, `read_group()` calls `read_insert()` to check each `command_ok` response in submission order, then calls `consume_sync()`.

<!-- source: example/pipeline/main.cpp -->
```c++
const auto pl = connection->pipeline();
send_group( *pl, first );
send_group( *pl, second );

// Keep at most two groups outstanding.
read_group( *pl, first );
send_group( *pl, third );

// The third group is already queued when we discover the duplicate.
read_failed_group( *pl, second );
read_group( *pl, third );

// An empty pipeline still owns command access.
pl->finish();
```

Consuming the first marker makes room for the third group. The example prints responses immediately. If your consumer is full, wait for capacity before submitting more.

| Group | IDs | Outcome |
|---|---|---|
| `first` | `1, 2, 3` | All three inserts commit. |
| `second` | `4, 4, 5` | The first insert executes. The duplicate rolls it back and PostgreSQL skips `5`. |
| `third` | `6, 7, 8` | All three inserts commit in the next implicit transaction. |

`read_failed_group()` checks that the first insert of `4` succeeds and catches the expected `unique_violation` on the second.
It then reads the `pipeline_aborted` response for `5` and consumes the marker.
The third group is already outstanding, so the example reads it too. After `finish()`, an ordinary `SELECT` on the same connection verifies the committed IDs.
Unexpected errors end the program without attempting reuse.

Blocking retrieval suits these small commands and responses. For large or continuous workloads, [drive both directions in an event loop](#backpressure-in-an-event-loop).
For bulk insertion, compare a [multi-row `INSERT`](Statement.md#inserting-several-rows) or [COPY](Bulk-Transfer.md#choosing-a-bulk-transfer-strategy).

### What to limit

| Resource | Application limit |
|---|---|
| Pending commands | Successfully submitted commands still awaiting a terminal response |
| Outstanding groups | Groups started but not yet consumed through their markers |
| Client output | SQL and parameter bytes submitted between attempts to make I/O progress |
| Incoming results | Result sizes and [rows per chunk](Performance.md#choosing-a-chunk-size) for streamed queries |
| Application memory | [Bytes retained](Performance.md#memory-consumption) in results, converted objects and downstream queues |
| Outstanding writes | Work whose [transaction outcome](#what-confirms-a-commit) remains unconfirmed |

A few large JSON results can occupy more memory than thousands of integers. A command limit alone cannot guarantee a memory ceiling.

### When capacity returns

Count a command once `send()` succeeds. Use the [completion rules](#recognizing-command-completion) to update the count.

| Event | What becomes available |
|---|---|
| `try_flush()` returns `true` | Client output has drained. All pending commands still count. |
| `tuples_chunk` | The command still occupies its slot. You can release the rows after processing them. |
| Terminal result, complete statement SQL error or `pipeline_aborted` | One command slot |
| Consumed synchronization marker | One group slot |
| Consumer releases the last reference to a result | The memory held by that result |

You can finish reading every response and still have a full consumer queue. Check both limits before submitting more.
A free slot after an error does not mean it is safe to continue.

### Preserving transaction boundaries

Choose [which writes must commit together](#transactions-and-synchronization) before splitting a batch.

| Requirement | Approach |
|---|---|
| Smaller implicit transactions are acceptable | Submit smaller synchronized groups. |
| All writes must commit together | Start an explicit transaction, process bounded synchronized groups inside it and finish the pipeline before committing. |
| The current implicit group must stay open | Request intermediate results with [`send_flush_request()`](#pipeline-flush-requests). |

For example, to keep one implicit group open while limiting pending commands to three, read the first three responses before sending D.

```text
Submit    A B C   send_flush_request()
Consume   A B C
Submit    D E F   sync()
Consume   D E F   sync marker
```

Before waiting for results at the command limit, queue the planned sync or request intermediate results. Otherwise PostgreSQL may still be buffering the responses.
The flush request itself may remain in the client output buffer. It has no response of its own, does not commit the group and cannot recover an aborted pipeline.
Limiting pending commands within a transaction does not limit its duration or release its locks.

### Backpressure in an event loop

**While client output is pending, service both reads and writes.** Waiting only for writable space can deadlock if PostgreSQL is waiting for you to read its responses.

| Situation | Action |
|---|---|
| Submission limit reached | Stop submitting and continue processing responses as capacity permits. |
| Consumer full, output pending | Stop submitting. Keep [driving socket I/O](Event-Loop.md#driving-a-query) in both directions. |
| Consumer full, output flushed | [Pause input](Event-Loop.md#consumer-backpressure) until the consumer has room. |
| Consumer ready again | Try the next expected response from buffered input before waiting for socket readiness. |
| Turn budget exhausted | [Post a continuation](Event-Loop.md#buffered-data-and-fairness) for a later turn. |
| Failure requires recovery | Stop normal submission and follow the [recovery procedure](#recovering-from-failures). |

Reading to make progress on writes can accumulate data in libpq even when the application queue is bounded.
Allow for that buffering when choosing submission limits.

### Tuning the limits

Vary **commands per group** and **groups outstanding** separately under a representative workload.
Measure throughput, time to the first result, end-to-end latency, peak memory and consumer queue occupancy. Check how much work remains to drain after a failure.

Larger implicit groups can lengthen transactions. More groups in flight can let more work commit before you observe an error.
Either change can increase buffering and leave more commands waiting behind an expensive query.
Increase a limit only while throughput improves enough to justify the extra memory, latency and recovery work.

## Recovering from failures

To return to ordinary queries on the same connection, keep the pipeline and any parent transaction alive.

1. Stop submitting application commands. Save the original exception, [SQL diagnostics](Error-Handling.md#structured-diagnostics) and the affected request or group.
2. Check `is_open()` and [which responses are outstanding](#matching-results-to-commands). If the connection is closed or you have lost track of the responses, [replace the connection](#abandonment-and-reuse).
3. If [`pl->needs_sync()`](#consuming-synchronization-markers) is true, decide [whether it is safe to send a sync](#partially-submitted-groups).
4. [Drain all outstanding groups](#draining-a-pipeline), including skipped commands and markers. Record further failures without losing the original one.
5. Call [`finish()`](#finishing-a-pipeline).
6. [Roll back a failed transaction](Error-Handling.md#recovering-a-transaction-or-savepoint) or [recover the savepoint](Transaction.md#savepoint-recovery-decisions), then check [connection reuse](Error-Handling.md#can-i-reuse-the-connection).

To stay in pipeline mode, you can continue after consuming the affected marker if the transaction state permits it. Keep processing any work already queued in order.

### Choosing a recovery action

| What happened | What to do |
|---|---|
| Local validation or parameter conversion failed before submission | Exclude the rejected command. Check whether [earlier submissions may commit](#partially-submitted-groups). |
| Conversion or application processing failed after retrieval | Resume from the [next expected response](#exceptions-and-result-processing). The same command may have more chunks. |
| PostgreSQL rejected a statement | Save the error. Read skipped results and the group’s marker. |
| [Deferred SQL error at synchronization](#deferred-errors-at-synchronization) | Record the group failure and read the pending marker. |
| `pipeline_aborted` | Mark the command as skipped. Look earlier in the group for the cause. |
| `in_failed_sql_transaction` (`25P02`) | Find the original transaction error, possibly in an earlier group. Drain and exit before rollback. |
| Premature `consume_sync()` or `finish()` | Correct the order and retry. The rejection leaves pending work intact. |
| Allocation of a marker failed before submission | The group is still open. Retry `sync()` only if appropriate. |
| libpq failed to send a sync | taoPQ closed the connection. Check write outcomes before retrying. |
| Transport failure or uncertain response order | Close the connection if still open and obtain another one. |
| Cancellation or deadline expiry | [Allow time for cleanup](#cancellation-and-deadlines) or abandon the connection. |

### Later groups can still execute

Suppose B fails on the server in this sequence of ordinary implicit transactions.

```text
Group 1    A → B → C → sync
Group 2    D → E     → sync
Group 3    F         → sync
```

PostgreSQL rolls back A and skips C. D and E can commit together, and F can commit independently.
**Later groups may already have committed by the time you observe B’s failure.** Stopping submission cannot retract them. Read through all three markers to learn the outcomes.

Inside an explicit transaction, [the failure persists across synchronization points](#when-a-command-fails). Later commands can fail with `25P02`.

### Partially submitted groups

Suppose you submit A, parameter conversion rejects B locally and you never send C. PostgreSQL did not receive B, so A can still succeed.

| Situation | Decision |
|---|---|
| A may commit on its own in an implicit group | Send the missing sync, drain the group and finish. |
| A must roll back inside an explicit transaction | Synchronize, drain and finish, then roll back the transaction or enclosing savepoint. |
| A must roll back in an open implicit group | Close the connection without sending a sync. |
| You already sent the sync for the implicit group | Check the [transaction outcome](#what-confirms-a-commit) before retrying. |

Closing without a sync protects only ordinary transactional changes in the still-open implicit group. It cannot undo earlier commits, [commands that force a commit](#transactions-and-synchronization) or nontransactional effects.
If the writes must commit together, start an explicit transaction before submitting them and roll it back if submission fails.

### Draining a pipeline

For a fixed batch, use the known response order. This example starts with an [idle connection](Connection.md#creating-a-connection) named `connection` and uses `<tao/pq.hpp>` and `<iostream>`.
The SQL exception consumes the first response. The second command still has a result, even though PostgreSQL skipped it.

```c++
const auto pl = connection->pipeline();
pl->send( "SELECT 1 / 0" );
pl->send( "SELECT 1" );
pl->sync();

try {
   (void)pl->get_result();
}
catch( const tao::pq::division_by_zero& e ) {
   std::cerr << "First command failed. " << e.what() << '\n';
}

const auto second = pl->get_result();
if( second.status() ==
    tao::pq::result_status::pipeline_aborted ) {
   std::cerr << "Second command skipped\n";
}

pl->consume_sync();
pl->finish();
```

The marker ends this single group, so `finish()` can now succeed. A [deferred error](#deferred-errors-at-synchronization) at the marker would require another read.

For a dynamic queue, start from the next expected response. This pseudocode assumes all required syncs have been submitted and the connection remains usable.

```pseudocode
while pl->has_pending_result():
    read the next response
    on a complete statement SQL error:
        record the failure and advance past the command
    on an empty query response:
        record the error and advance past the command
    on a deferred SQL error at synchronization:
        record the group failure and keep the marker pending
    on a result:
        update the queue according to the result status
    on an unrecoverable failure:
        close the connection and stop
```

In an event loop, use [`try_get_result()`](#nonblocking-retrieval) for commands and markers. On `std::nullopt`, keep the queue unchanged and [drive socket I/O](Event-Loop.md#driving-a-query).
While draining, [select chunk mode](#selecting-chunk-mode) for each query you need to stream, even when discarding the rows. After a statement error, read the skipped responses and the marker before selecting chunk mode again.

### Cancellation and deadlines

Cancellation targets whichever command is running on the backend. The intended command may have finished, a later command may be cancelled and subsequent groups can still execute.
Successful dispatch alone cannot tell you which command was affected. Continue reading responses and [finish dispatch](Cancellation.md#recovering-the-connection) before issuing unrelated work or rolling back. Discard the connection if a late cancellation could still reach it.

| Event | Consequence |
|---|---|
| PostgreSQL `statement_timeout` | Handle the statement error, normally `query_canceled`, and process the remaining responses. |
| Synchronous retrieval times out | taoPQ closes the connection. Check any uncertain writes. |
| Application deadline expires in an event loop | Choose whether to abandon the connection or [allow a cleanup budget](Event-Loop.md#execution-and-cleanup-deadlines). |
| Cleanup budget expires | Remove socket watches, close the connection and check write outcomes separately. |

Each blocking `get_result()` or `consume_sync()` starts a fresh relative timeout. Use [one absolute deadline](Timeouts.md#one-deadline-for-a-request) to limit waits across the batch.

### Abandonment and reuse

| Action | Consequence |
|---|---|
| Call `finish()` with unread responses or an unsynchronized group | `std::logic_error` leaves the pipeline active. |
| Release the last owner of the pipeline | The destructor tries to exit without sending a sync. If it cannot exit, it closes the connection. |
| Close the connection | All owners lose the session. |
| Release your connection pointer while a pipeline is active | The pipeline [keeps the checkout alive](Connection-Pool.md#ownership-and-return) until it finishes or is destroyed. |
| Finish a pipeline inside a failed transaction | The transaction still needs rollback. |

`is_open()`, `is_idle()` and `pipeline_status()` each describe only [part of the connection state](Error-Handling.md#what-connection-status-tells-you).
None confirms that you consumed all responses or that the session is ready for unrelated work.

### Deciding whether to retry

> [!WARNING]
> **Recovering the connection does not make replaying the pipeline safe.** Retrying the whole pipeline can duplicate writes in earlier or later groups.

Track outcomes per implicit group or explicit transaction. Distinguish skipped commands from failed ones and keep the original diagnostics.
[Reconcile uncertain writes](Error-Handling.md#reconciling-an-uncertain-write) before repeating work. Apply the [retry criteria](Error-Handling.md#retry-decisions) to each unit of work.

## Operations

A `pipeline` shares [query operations](Transaction.md#operations-shared-with-pipelines) with transactions.
Use `send()` to queue commands and the following operations to control the pipeline.

| Operation | Effect |
|---|---|
| [`needs_sync()`](#consuming-synchronization-markers) | Check whether the current group has unsynchronized commands. |
| [`sync()`](#consuming-synchronization-markers) | Queue a marker for later consumption. |
| [`send_flush_request()`](#pipeline-flush-requests) | Request buffered responses within the group. |
| [`consume_sync()`](#consuming-synchronization-markers) | Wait for and consume the next due marker. |
| [`finish()`](#finishing-a-pipeline) | Leave after consuming all results and markers. |

For [nonblocking retrieval](#nonblocking-retrieval), use [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) for both commands and markers and [drive client output](Event-Loop.md#driving-a-query).

## Pipeline ownership

```c++
// connection and transaction
[[nodiscard]] auto pipeline() -> std::shared_ptr< pq::pipeline >;
```

| Open with | When to use it | Where to resume after `finish()` |
|---|---|---|
| `connection->pipeline()` | No handle owns command access. | On the connection |
| [`tr->pipeline()`](Transaction.md#opening-a-pipeline) | A direct transaction, database transaction or savepoint is current. | On `tr` |

The pipeline keeps the connection and any parent transaction alive and has exclusive command access until it finishes.
After you consume the last synchronization marker, [`connection->is_idle()`](Session.md#checking-status) can return `true` while the pipeline still owns the connection.
Opening another pipeline, submitting statements through the connection or using the parent transaction to send commands or read results throws `std::logic_error`.
You can still drive [socket I/O](Event-Loop.md#driving-a-query) through the connection.
This also applies while [recovering from a failed command](#recovering-from-failures).

Keep the returned shared pointer until you have consumed every response and called [`finish()`](#finishing-a-pipeline).
To continue in another callback, keep the pipeline with your [record of outstanding commands](#matching-results-to-commands). The connection alone cannot resume the queue.
[Releasing the last owner](#abandonment-and-reuse) with unfinished work closes the connection.

Opening a pipeline with [pending results or retained streaming mode](#opening-a-pipeline-after-streaming) throws `std::logic_error`.
A closed connection or failed libpq call during entry raises `tao::pq::connection_error`. Failed entry leaves command ownership unchanged.

## Consuming synchronization markers

```c++
[[nodiscard]] auto needs_sync() const noexcept -> bool;
void sync();
void consume_sync();
```

`needs_sync()` reports whether any `send()` has succeeded since the pipeline opened or the last successful `sync()`.
It does no I/O and returns false after `finish()` or connection closure.
[Flushing](#pipeline-flush-requests) and reading every command result leave the group open.
After `sync()`, `needs_sync()` is false even while [`has_pending_result()`](Transaction.md#pending-results) is true for the queued marker.

After successfully submitting a batch in groups, synchronize the last group only if it has commands.

```c++
if( pl->needs_sync() ) {
   pl->sync();
}
```

If submission failed, [decide whether the partial group may commit](#partially-submitted-groups) first.

Each successful `sync()` queues one marker, even for an empty group.
Read every command result before consuming its marker, including the final empty result of a successful chunked query.
You can mix `get_result()` and [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) to read commands and markers in order.
Reading a `result_status::pipeline_sync` result consumes that marker.

`consume_sync()` waits for the next marker only when it is due.
Calling it with no marker queued or with an unread command before the marker throws `std::logic_error`.
The check happens before reading input, polling or applying a deadline. Even with an expired deadline, the rejection leaves the connection and pending results intact.
Read the outstanding results or [decide whether to send the missing sync](#partially-submitted-groups) before retrying. Normal [deadlines](Connection.md#timeouts) apply to the next valid blocking read.

If allocating a marker fails, `std::bad_alloc` propagates before submission. The group remains open and you can retry the sync.
If libpq fails while sending the sync, taoPQ closes the connection and throws `tao::pq::connection_error` because it cannot confirm the marker's position.

After a [statement failure](#when-a-command-fails), read each skipped result and the marker. If `consume_sync()` throws a [deferred SQL error](#deferred-errors-at-synchronization), call it again or read the marker with `get_result()`.
An unexpected result status raises `tao::pq::error`. Both `sync()` and `consume_sync()` throw `std::logic_error` after `finish()` and `tao::pq::connection_error` if the connection closes while the pipeline is active.

### Finishing a pipeline

```c++
void finish();
```

Call `finish()` to exit pipeline mode and release command access. Once it succeeds, further calls to `finish()` have no effect.
If results or markers are pending or the last group still needs a sync, `finish()` throws `std::logic_error` and leaves the pipeline active.
[Drain the pipeline](#draining-a-pipeline) before retrying. A closed connection or failed libpq call during exit raises `tao::pq::connection_error`.

The [pipeline destructor](#abandonment-and-reuse) never sends a sync because it could commit a partially submitted group.
Keep an explicit database transaction alive until after `finish()`. With `connection->transaction()->pipeline()`, the pipeline owns the only reference to its parent, so finishing or destroying it [closes the connection](Transaction.md#mixing-synchronous-and-nonblocking-operations) to avoid waiting for rollback.

## Opening a pipeline after streaming

After using chunk mode **outside a pipeline**, [finish the stream](Transaction.md#stopping-a-stream-early) and complete a regular query on the same connection before opening a pipeline.
Even after you read the entire stream, libpq can carry the streaming mode into the first pipelined query and split its result into several parts.
taoPQ enforces this rule on all supported libpq versions, including when a streamed query ends with an error.

While results are pending, pipeline entry throws `std::logic_error`. Once the stream is complete, `tr->pipeline()` and `connection->pipeline()` throw `std::logic_error` if the streaming mode remains set.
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
void send_flush_request();
```

Use `pipeline::send_flush_request()` to read intermediate results without ending the current group of commands.
The second command below depends on the first value, so the first conversion must happen while the group is open.
If that conversion fails, synchronizing can [commit earlier writes](#transactions-and-synchronization). For this read-only group, send and consume a sync before finishing, or close the connection.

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
| `pipeline::sync()` | Queues a synchronization point and attempts to flush client output. |

[libpq](https://www.postgresql.org/docs/17/libpq-pipeline-mode.html) can buffer the request itself. `get_result()` drives the client flush and waits using the regular timeout. In a custom event loop, drive `connection::try_flush()` as usual.
A flush request has no result of its own. It neither commits an implicit transaction nor recovers an aborted pipeline.
Always send and consume a synchronization point before finishing the group, even after reading the last query result.
If you call `finish()` with commands sent since the last sync, taoPQ throws `std::logic_error` and leaves the pipeline active.
Before synchronizing after a failure, check whether [the partial group may commit](#partially-submitted-groups).

Calling `send_flush_request()` on a finished pipeline or during notice or notification delivery throws `std::logic_error`.
A closed connection or failed native request raises `tao::pq::connection_error`.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
