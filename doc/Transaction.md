# Transaction

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Choose `connection::transaction()` to group statements in one database transaction. Use [`direct()`](#direct-transactions) for autocommit or [`subtransaction()`](#creating-transactions) to isolate a recoverable failure.
For the PostgreSQL model, see [transactions](https://www.postgresql.org/docs/current/tutorial-transactions.html).

## Synopsis

`transaction` and `pipeline` are noncopyable and nonmovable. Their shared owners keep the connection alive.
Only the [current owner](#transaction-ordering) can issue commands. Check [outcomes](Error-Handling.md#transaction-outcomes) before retrying a failed commit.

| Owner | Operation | Return and effect |
|---|---|---|
| `transaction` | `execute(statement, args...)` | [`result`](#statement-execution). Submits and waits. |
| `transaction` | `subtransaction()` | [`std::shared_ptr<transaction>`](#construction-and-failure-guarantees). Waits for start. |
| `transaction` | `pipeline()` | [`std::shared_ptr<pipeline>`](Pipeline.md). Transfers command access to the pipeline. |
| `transaction` | `commit()`, `rollback()` | `void`. [Finish synchronously](#terminating-a-transaction), possibly waiting for server responses. |
| `transaction` | `subtransaction_start()`, `commit_start()`, `rollback_start()` | [Move-only attempts](#nonblocking-transaction-control). Poll to completion. |
| `transaction_base` | `send(statement, args...)` | `void`. Submits work without waiting for the result. Retain the owner. |
| `transaction_base` | `get_result()`, `try_get_result()` | `result` or [`std::optional<result>`](#nonblocking-result-retrieval). Only the first waits. |
| `transaction_base` | `set_single_row_mode()`, `set_chunk_mode(int rows)` | `void`. Select [streaming](#streaming-query-results) before reading input. |
| `transaction_base` | `consume_pipeline_sync()` | `void`. Wait for a due [synchronization marker](Pipeline.md#consuming-synchronization-markers). On `pipeline` use `consume_sync()`. |
| `transaction_base` | `connection() const noexcept` | [`std::shared_ptr<connection>`](#accessing-the-connection) by value. |

See [statement types](Statement.md#statement-types) for the accepted SQL and prepared statement arguments.

Both `transaction` and `pipeline` publicly inherit `transaction_base`. Use a `transaction_base&` to borrow either object in code that sends statements or retrieves results.
On a non-const object, `shared_from_this()` returns a `std::shared_ptr<transaction_base>` sharing ownership of the same object. The const overload returns a `std::shared_ptr<const transaction_base>`.
Keep the original typed pointer for transaction control or pipeline operations.

taoPQ controls construction and transaction ordering. Both `transaction` and `pipeline` are final.
To add behavior, wrap a factory-provided handle or pass a reference to a helper function.

## Creating Transactions

Call [`connection->transaction()`](Connection.md#creating-transactions) to start a top-level database transaction or `connection->direct()` to use [autocommit](#direct-transactions).
Both return a `std::shared_ptr<tao::pq::transaction>`. Copying the pointer shares ownership of the same transaction and its connection.

Call `subtransaction()` on the current transaction to create a child.

```c++
auto tao::pq::transaction::subtransaction()
   -> std::shared_ptr< tao::pq::transaction >;
```

A child of a direct transaction starts a top-level database transaction. Committing or rolling back that child returns control to the direct transaction.
Within a database transaction, each call to `subtransaction()` creates a savepoint. You can nest savepoints by calling `subtransaction()` on the child.
SQL logs show names such as `"TAOPQ_1"` and `"TAOPQ_2"`. The same name identifies the savepoint when taoPQ rolls back to it or releases it.
Each connection has its own sequence, which continues across transactions and when the connection returns to a pool.
If this sequence is exhausted, creating a nested subtransaction throws `tao::pq::error` before sending the savepoint command.
Different connections can use the same name. The names are internal and applications should not rely on their exact values.

### Construction and failure guarantees

`connection->transaction()` and `direct->subtransaction()` start a database transaction and require an idle connection.
They reject an existing transaction opened with manual `BEGIN`. Creating a savepoint requires a parent in a valid, uncommitted database transaction.
Finish reading any pending results and exit pipeline mode before starting either kind of transaction.

An invalid state on an open connection throws `std::logic_error` before sending SQL. A closed connection raises `tao::pq::connection_error`.
taoPQ prepares both rollback and release commands before registering a savepoint or sending SQL.
If a precondition fails or local preparation throws, the previous transaction remains current and any pending results remain available.

Once taoPQ attempts to send `START TRANSACTION` or `SAVEPOINT`, it requires a successful command result, the end of the response and the expected transaction state.
If any step fails, taoPQ closes the connection and propagates the original exception. No transaction object is returned and no rollback is attempted for an unconfirmed start.
An existing parent then refers to a closed connection. The pool discards the connection on return.

## Nonblocking Transaction Control

Use these operations to manage a transaction from an [event loop](Event-Loop.md#event-loop). Both move-only attempt types are available through `<tao/pq.hpp>`.

| Start an operation | Attempt type | Successful `poll()` |
| --- | --- | --- |
| `c->transaction_start(...)` | `transaction_attempt` | A new `std::shared_ptr<tao::pq::transaction>` |
| `tr->subtransaction_start()` | `transaction_attempt` | A new child transaction |
| `tr->commit_start()` | `transaction_finish_attempt` | `true` after commit or savepoint release |
| `tr->rollback_start()` | `transaction_finish_attempt` | `true` after rollback and any required savepoint release |

`transaction_start()` takes the same [isolation and access options](Connection.md#creating-transactions) by value as `transaction()`, in either order. Both are optional.
A child of a direct transaction starts a database transaction. A child of a database transaction creates a savepoint.

### Driving an attempt

Both attempts expose `interest() const → socket_interest` after a pending step. `transaction_attempt::poll()` returns `std::shared_ptr<transaction>`. `transaction_finish_attempt::poll()` returns `bool`.
Call `poll()` immediately. A null transaction pointer or `false` means the operation needs more I/O.
Follow the [common polling protocol](Event-Loop.md#polling-an-attempt). Use `interest()` to watch for reading and, when requested, writing. Poll again on either event and update the registration after each incomplete poll.
Use [level-triggered readiness or recheck current readiness](Event-Loop.md#readiness-and-event-triggering) when rearming.
Unlike connection establishment and cancellation, a transaction attempt can need both directions at once.

```c++
check_deadline( deadline );
const auto tr = complete( c->transaction_start( tao::pq::access_mode::read_only ), deadline );
try {
   // Use send() and try_get_result() here.
   commit( *tr, deadline );
}
catch( ... ) {
   rollback_after_error( *tr, deadline );
   throw;
}
```

The [complete example](../example/event_loop/main.cpp) uses the [shared wait helper](../example/attempt.hpp) and [transaction helpers](../example/event_loop/transaction.hpp) to handle failures and deadlines.
The attempt sends the command as soon as possible. It flushes output, consumes input and processes buffered results internally.
It never waits for socket readiness, uses the connection timeout or invokes the polling callback. Logging, notice and notification callbacks still run synchronously.
The event loop owns the deadline. Remove registrations before releasing the attempt or closing the connection.

### Ownership and recovery

An attempt retains the transaction, its parents and the connection, including any pool checkout.
Until it finishes, the attempt has exclusive use of the connection protocol. Other commands, result reads, pipeline changes, explicit notification processing, `try_flush()`, `is_busy()` and `consume_input()` throw `std::logic_error`.
You can inspect status, change handlers or timeouts, use an existing cancellation handle or call `close()` outside callbacks. Native libpq access bypasses these checks.
A moved-from or completed attempt rejects `poll()` and `interest()` with `std::logic_error`.
Recursive polling from a callback also throws `std::logic_error` and leaves the outer operation in progress.

Moving an attempt transfers ownership. For both start and finish attempts, a running `poll()` retains the original operation even if a callback moves, overwrites or destroys the handle.
If the operation remains pending, resume it through the handle that now owns it. If no handle remains, taoPQ abandons the pending operation as `poll()` returns.

The usual [construction](#construction-and-failure-guarantees) and [termination](#terminating-a-transaction) checks apply.
Order errors, pending results on commit, pipeline mode and local allocation failures leave the original owner in place. A [retry callback](#retrying-transactions) cannot finish its managed transaction.
Once accepted, a finish attempt consumes the transaction on success or failure. A successful child operation restores its parent only after the entire response has been read.
On a direct transaction with no pending results, either finish operation completes locally on the first poll.

* Rollback drains pending results, including errors, single rows and chunks, before submitting SQL. It does not cancel the query. A savepoint rollback sends `ROLLBACK TO`, then `RELEASE` after the first command succeeds.
  One `poll()` can drain many buffered results. If other callbacks need frequent turns, consider [processing results in batches](Event-Loop.md#buffered-data-and-fairness) before calling `rollback_start()`. Once rollback starts, advance only the finish attempt.
* A failed start, rollback or savepoint command after submission closes the connection and propagates the original error. Failure while draining, including an active COPY, also closes the connection.
* A top-level commit follows the [same outcome rules as synchronous commit](#committing-a-transaction). A closed connection before submission raises `connection_error`. Losing confirmation after attempting submission raises `transaction_outcome_unknown` with the original exception nested. The first definitive response fixes the outcome across polls. Cleanup failure closes the connection and preserves success, `commit_rolled_back` or the server's SQL exception.
* At a hard deadline, call `c->close()` and then `poll()` once more to report the outcome. Never assume that closing the connection rolled back a submitted commit.

The example checks its [submission deadline](Event-Loop.md#notifications-and-deadlines) before `commit_start()`. If the query fails, it attempts rollback only while time remains. Otherwise it closes the connection and propagates the original error.
Once a commit is in flight, the final poll preserves a success or rejection already recorded by the attempt. Without confirmation it throws `tao::pq::transaction_outcome_unknown`.
The same rule applies to [transport failures](Error-Handling.md#transport-failures). A failed flush or read before confirmation leaves the connection error nested in `transaction_outcome_unknown`. After confirmation, cleanup can invalidate the connection and report `transaction.commit_cleanup_failed` without changing the outcome.
After a successful commit, the example skips deallocation on a closed connection. If time runs out or deallocation fails, it discards the session and keeps the confirmed success.

Outside `poll()`, destroying or overwriting an unfinished attempt abandons it immediately.
Abandonment closes the connection without waiting for a response, cancelling the query or issuing rollback.
An abandoned top-level commit logs `commit_outcome_unknown` before confirmation or `commit_cleanup_failed` after confirmation. Destruction cannot return an outcome.
After a successful start, **abandoning the transaction closes the connection**. To keep the session, drive `commit_start()` or `rollback_start()` to completion before releasing the transaction.
See [transaction destruction](#transaction-destruction) for the rules when mixing synchronous and nonblocking operations.
Keep a parent alive while finishing its child. If finishing the child releases the last owner of a database transaction, taoPQ closes the connection to avoid blocking in the parent's destructor.

## Retrying Transactions

First check whether one SQL statement can do the work. To increment a counter, let PostgreSQL update the row and return its new value in one round trip.
This example assumes a unique `id` and a non-null integer `n`. If no counter matches, `as<int>()` throws [`result_error`](Result.md#expected-rows-and-columns).

```c++
const auto updated = conn->execute(
   "UPDATE counters SET n = n + 1 WHERE id = $1 RETURNING n", 1 ).as< int >();
```

Use `retry_transaction()` on a connection or pool only when the **entire operation is safe to repeat**.
Each attempt starts a new top-level database transaction, calls your function and commits if the function returns normally.
A serialization failure or deadlock can cause taoPQ to run the function again, including all reads and decisions that determine what to write.
Ordinary `execute()`, `transaction()` and `commit()` calls never opt you into retries.

Suppose at least one member must remain on call for each shift. The table `on_call` has primary key `(shift_id, member_id)`.
For this approach to work, every operation that removes a member must enforce the rule under [serializable isolation](https://www.postgresql.org/docs/17/transaction-iso.html#XACT-SERIALIZABLE).
Otherwise two members could each see the other on duty and both leave.

<!-- source: test/integration/retry_transaction.cpp -->
```c++
const auto leave_shift = [ shift = 7, member = 42 ]( const std::shared_ptr< tao::pq::transaction >& tr ) {
   const auto count = tr->execute( "SELECT count(*) FROM on_call WHERE shift_id = $1", shift ).as< long long >();
   if( count < 2 ) {
      return false;
   }
   return tr->execute( "DELETE FROM on_call WHERE shift_id = $1 AND member_id = $2", shift, member ).rows_affected() == 1;
};
const bool removed = conn->retry_transaction( leave_shift, { .isolation = tao::pq::isolation_level::serializable } );
```

If two members try to leave a two-person shift concurrently, PostgreSQL can reject one transaction.
On retry, `leave_shift` counts again and can decide to keep the last member on duty.
The caller receives `true` only after a confirmed removal. A result of `false` means no row was removed, either because too few members remained or because the member was absent.
Notify the member of a removal only if the call returns `true`.

### Options and ownership

Include `<tao/pq.hpp>` for the complete API. The options aggregate is also available in `<tao/pq/transaction_retry_options.hpp>`.

```c++
namespace tao::pq
{
   struct transaction_retry_options
   {
      std::size_t max_attempts = 3;
      isolation_level isolation = isolation_level::default_isolation_level;
      access_mode access = access_mode::default_access_mode;
      std::function< void( std::size_t, const sql_error& ) > on_retry = {};
      std::optional< std::chrono::steady_clock::time_point > deadline = std::nullopt;
   };
}
```

* `max_attempts` includes the first attempt. One gives automatic transaction management without replay. Zero throws `std::invalid_argument` before checkout or transaction creation.
* An unknown `isolation` or `access` value throws `std::invalid_argument` when starting the transaction, before sending `START TRANSACTION` or calling the transaction body. A pool checkout can already have taken place.
* Each attempt uses the specified [isolation and access modes](Connection.md#creating-a-database-transaction). The defaults inherit the session settings.
* The optional [retry deadline](#one-deadline-across-attempts) limits all attempts together. By default the helper applies no additional time limit.
* Options are passed by value. Passing an lvalue copies the options and its callback. Changing the original options during execution leaves the active call unchanged.
* The helper borrows the work callable for the synchronous call and invokes the same object as an lvalue each time. Move-only callables are supported. Captured state persists across attempts.
* The argument is a borrowed `const std::shared_ptr< tao::pq::transaction >&`. You may copy the pointer during the invocation. Release all copies before returning, including any held by child operations. Do not retain a pool checkout obtained through the transaction.
* Return `void` or a value that can be moved and destroyed without throwing. References and potentially throwing moves are rejected at compile time. Move-only values and `tao::pq::result` work. A failed commit discards the provisional value. Pointers and views must still refer to live storage after the attempt ends.

`connection::retry_transaction()` keeps the same connection alive throughout the call. The [usual start conditions](#construction-and-failure-guarantees) apply. It never reconnects.
`connection_pool::retry_transaction()` keeps the pool alive, borrows a connection for each attempt and releases its checkout before calling `on_retry`.
A later attempt can use another session. Avoid relying on temporary tables, session settings or prepared statements unless you arrange for them on every checkout.

### One deadline across attempts

As an alternative to the connection call above, pass the same `leave_shift` function to a pool.
Compute one deadline for up to five attempts, including checkout and backoff.
The callback uses `std::min` from `<algorithm>` and `std::this_thread::sleep_until` from `<thread>`.

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 2s;
const bool removed = pool->retry_transaction(
   leave_shift,
   { .max_attempts = 5,
     .isolation = tao::pq::isolation_level::serializable,
     .on_retry = [ deadline ]( std::size_t, const tao::pq::sql_error& ) {
        std::this_thread::sleep_until( std::min( deadline, std::chrono::steady_clock::now() + 10ms ) );
     },
     .deadline = deadline } );
```

* On a pool, every attempt uses [`connection(deadline)`](Connection-Pool.md#checkout-with-a-deadline) with the original time point. Establishment, reset and initialization consume the same budget. The pool releases the checkout before backoff.
* On a connection, the earlier of the supplied deadline and the existing [connection deadline](Connection.md#timeouts) applies throughout the call. The helper restores the previous deadline on success and on exceptions.
* During an attempt, `set_deadline()` can shorten the limit. A later time point is capped at the shared limit and `reset_deadline()` restores that limit. The same protection applies to the direct connection during `on_retry`. Each new attempt starts with the shared limit.
* The relative [operation timeout](Connection.md#timeouts) still applies independently. The helper gives no extra time to commit, roll back or retry.
* Checks are cooperative. The helper checks before starting work, before commit and around `on_retry`. It cannot interrupt application code or blocking libpq calls. Manage waits for nonblocking operations yourself.

### Failure and replay rules

Only `tao::pq::serialization_failure` (`40001`) and `tao::pq::deadlock_detected` (`40P01`) qualify for replay.
Let these exceptions escape the work function. For an error during the work, the managed transaction must be in PostgreSQL's failed state and rollback must succeed.
An exception from an unrelated connection while the managed transaction remains healthy, or an error already recovered by rolling back a savepoint, propagates without replay.

| Failure | Behavior |
|---|---|
| Zero `max_attempts` | Throw `std::invalid_argument` even if the deadline has expired. |
| Deadline expired before the first attempt | Throw `timeout_reached` without checkout, SQL or work callback. |
| Checkout, initialization or transaction start fails | Propagate immediately, before invoking the work. |
| Deadline expires after start or the work returns after expiry | Skip any remaining work and commit submission. Attempt rollback under the same deadline. Expired rollback closes the connection and throws `timeout_reached`. |
| Eligible error during work | Roll back, then retry if attempts remain. A rollback failure closes the connection and propagates the cleanup exception instead. |
| PostgreSQL rejects the commit with an eligible error | The transaction has ended. Retry if attempts remain. If cleanup closed the connection, only the pool can retry on another checkout. |
| Eligible failure after successful cleanup, no attempts left | Propagate the original SQL exception even if time has also run out. |
| Otherwise eligible retry, deadline reached before or during `on_retry` | Throw `timeout_reached` with the SQL error [nested](Error-Handling.md#retry-decisions). Skip the callback if time has already run out. Skip the next attempt in either case. |
| `on_retry` throws | Propagate the callback exception even if the deadline has passed. |
| Commit confirmed | Return success even after expiry. Discard the connection if subsequent cleanup fails. |
| [Uncertain commit](Error-Handling.md#taopqtransaction_outcome_unknown) | Propagate immediately, even when the nested exception would otherwise qualify. |
| Other exceptions, including cancellation, timeouts, constraint violations and `commit_rolled_back` | Clean up any remaining transaction and propagate without replay. |

A failed rollback takes precedence over the original failure and stops all retries.
If a retry is scheduled, `on_retry` runs synchronously after cleanup and before the next checkout or transaction start.
It receives the one-based number of the failed attempt and a reference to the exception valid for the callback only.
Copy any diagnostics you need later. Throwing from `on_retry` stops the loop and propagates that exception.
There is no built-in delay. Use the callback for logging or [backoff within the shared deadline](#one-deadline-across-attempts).

The helper owns the top-level transaction. Calling its `commit()` or `rollback()` inside the work throws `std::logic_error`.
You can use savepoints, COPY and pipelines. Finish them and read all pending results before returning.
Returning with another owner of the managed transaction throws `std::logic_error`. An unfinished child or manual pipeline can prevent rollback and force the connection to close.
Do not issue manual transaction control SQL or change the transaction through the native pointer. These operations bypass the ownership checks.

**Keep external effects out of the replayable function.** Rollback cannot undo an email, a write on another connection, consumption of an input stream or a change to captured C++ state.
PostgreSQL sequence increments also survive rollback. Defer external work until the helper returns or make it safe to repeat.
See [Retry decisions](Error-Handling.md#retry-decisions) for application-specific conflicts and uncertain outcomes.

## Statement Execution

Both `execute()` and `send()` accept SQL strings or [prepared identifiers](Statement.md#prepared-statements). This also applies to `send()` on a pipeline. All three follow the same [parameter count rules](Statement.md#positional-parameters).
Executing a statement on a connection object directly creates an implicit direct transaction and forwards the execution to that temporary transaction.
See [statement execution](Statement.md#execute) for parameter requirements.

Use `send()` followed by `get_result()` or [`try_get_result()`](#nonblocking-result-retrieval) to submit a statement and retrieve its result in separate calls. Outside pipeline mode, consume the result before sending the next statement on that connection.
You can reuse the [SQL buffer](Statement.md#statement-types) as soon as `send()` returns, even before calling `sync()` on a pipeline.

`execute()` takes its [timeout](Connection.md#timeouts) before sending the statement and keeps it through result processing.
With separate calls, each `get_result()`, `consume_sync()` or `consume_pipeline_sync()` starts a fresh relative timeout. All three use the connection's absolute deadline if one is set.
These methods take no arguments. See [migrating calls that passed a start time](Migration.md#migrating-calls-that-passed-a-start-time).
`send()` and `try_get_result()` leave deadlines to the application. An expired connection deadline on a subsequent blocking retrieval closes the connection with pending work, including between single rows or chunks and before a pipeline synchronization marker.

If the polling callback throws while `get_result()` is waiting for the next result, the transaction still owns the pending query.
When the connection remains open and no part of that result has been consumed, you can replace the callback and call `get_result()` again without resending the statement.
Timeouts and failures while draining a response still close the connection.
An [interrupted synchronous operation](Connection.md#interrupted-synchronous-operations) closes the connection even if the wait failed before the first result arrived.

A [cancellation handle](Cancellation.md#query-cancellation) can be created on the connection before `execute()` or after `send()`.
If PostgreSQL cancels a statement in an explicit transaction, roll back the transaction or the current savepoint before issuing more commands.

In autocommit mode, PostgreSQL can finish a statement and then reject the implicit commit, for example when checking a deferred constraint.
Outside pipeline mode, `execute()` or the final `get_result()` throws the corresponding [SQLSTATE exception](Error-Handling.md#sqlstate) with its diagnostics.
This also applies to prepared statements and statements with `RETURNING`. Rows or chunks already received do not establish that the changes committed.
taoPQ consumes the rest of the response within the same deadline. After a complete error response the connection is ready for another command.
If taoPQ cannot finish draining the response, it closes the connection.

### Nonblocking result retrieval

```c++
auto tao::pq::transaction_base::try_get_result() -> std::optional< tao::pq::result >;
```

After `send()`, use `try_get_result()` on the same transaction or pipeline to process input already buffered by libpq.
This works for SQL text and prepared statements. The method never waits for socket readiness, calls the polling callback or uses the configured timeout.
The [event loop](Event-Loop.md#event-loop) drives outgoing data with `try_flush()` and reads available input with `consume_input()`.

| Outcome | Meaning |
|---|---|
| A result | One complete result, streamed row or chunk, skipped pipeline command or sync marker is available. The returned result owns its data. |
| `std::nullopt` | More input is needed. Keep the owner alive and resume later without resending the command. |
| SQL exception | PostgreSQL reported an error. For a complete response the exception carries the same SQLSTATE and diagnostics as `get_result()`. |

**An empty result and an incomplete response are different.** A query returning zero rows still produces an engaged optional.
Both `get_result()` and `try_get_result()` throw `std::logic_error` if no result or sync marker is pending or the transaction is finished or out of order.
Keep track of how many responses you expect, including pipeline synchronization markers.

You can assign successive responses to the same optional. For an ordinary single-result query, the following loop uses the [example's socket wait helper](../example/attempt.hpp). It checks buffered input before waiting. Here `tr` belongs to `connection`, and `deadline` is an absolute time in libpq microseconds.
If the deadline expires with a response pending, [recover or close the connection](Event-Loop.md#notifications-and-deadlines) before reuse.

```c++
check_deadline( deadline );
tr->send( "SELECT $1", 42 );
std::optional< tao::pq::result > response;
while( !response ) {
   check_deadline( deadline );
   const bool write = !connection->try_flush();
   response = tr->try_get_result();
   if( !response ) {
      wait_for_socket( { connection->socket(), true, write }, deadline );
      connection->consume_input();
   }
}
const auto answer = response->as< int >();
```

Assigning `std::nullopt` clears an engaged optional. Both clearing it and [replacing its result](Result.md#copying-moving-and-assigning-results) invalidate views borrowed from the previous result. Finish using those views before the next assignment.

An ordinary command result is provisional until the end of its response. For example, a deferred constraint can fail after PostgreSQL reports the affected row count.
taoPQ retains the native result between calls and reports a late error in place of success. Keep the transaction alive even if [`is_busy()`](Session.md#checking-status) returned false.
Outside pipeline mode, the response remains pending until taoPQ delivers the result or reports its error.
Even if libpq has already parsed `ReadyForQuery`, a second `send()` or `execute()`, prepared statement management and entering pipeline mode throw `std::logic_error`.
Starting a child transaction or COPY, committing and accessing a large object in a database transaction throw `std::logic_error`.
These checks preserve the pending response. Continue reading it through the same transaction, or roll back the enclosing database transaction or savepoint.
A [direct transaction](#direct-transactions) must finish reading before either explicit finish operation.

You can switch to `get_result()` at any point to finish reading with the usual timeout. After an interrupted blocking wait, you can resume with `try_get_result()` if the connection is still open and the result has yet to be consumed.
A failed drain closes the connection.

For [streaming](#streaming-query-results), choose the mode immediately after submission. Process each `single_tuple` or `tuples_chunk` as it arrives.
Continue until `tuples_ok` or an exception. Previously delivered rows do not guarantee success.
For [pipelines](Pipeline.md#pipeline-mode), use `try_get_result()` for both commands and `pipeline_sync` markers. After an error, keep consuming `pipeline_aborted` results and the next marker.
If an implicit commit fails at synchronization, the marker remains pending. Call `try_get_result()` again.

**COPY requires its own [transfer API](Bulk-Transfer.md).** Encountering a COPY response in `try_get_result()` closes the connection and throws `tao::pq::error`.
Blocking `get_result()` retains its existing COPY recovery behaviour.

### Streaming Query Results

For a query that returns many rows, call `set_single_row_mode()` immediately after `send()` and before reading from the connection. Each call to `get_result()` returns one row until an empty result marks successful completion. To receive up to `rows` rows per result instead, call `set_chunk_mode(rows)` after `send()`. Pass a positive chunk size.

A nonpositive chunk size throws `std::invalid_argument`. Both mode setters throw `std::logic_error` if there is no pending query or a synchronization marker is next.
These checks run before the native mode call and its logging callbacks. You can correct the size and retry without resending the query.
If libpq rejects a mode change for a pending query, taoPQ throws `tao::pq::error`.

This example assumes `users.name` is non-null. The mode applies to this query only.
If names can be NULL, use `result.as<std::optional<std::string>>()` for each row.

```c++
auto tr = connection->direct();
tr->send( "SELECT name FROM users ORDER BY name" );
tr->set_single_row_mode();

while( true ) {
   const auto result = tr->get_result();
   if( result.empty() ) {
      break;
   }
   std::cout << result.as< std::string >() << '\n';
}
```

If a built-in conversion fails, [`e.diagnostics.row`](Result-Type-Conversion.md#after-a-conversion-failure) counts from zero within the current result. It is always `0` in single-row mode.

**Stopping before the final empty result leaves the response pending.** To reuse the connection after an early exit or a conversion failure, keep `tr` alive.
For this query, continue calling `tr->get_result()` until it returns the final empty result. Discard any remaining rows without converting them, then release `tr`.
Draining the response can block and a late server error can still propagate.

Destroying the last owner of a [direct transaction](#direct-transactions) with unread results closes the connection.
This applies even when only the final empty result remains. The [streaming test](../test/integration/single_row_mode.cpp) exercises both paths after a conversion failure.

See [PostgreSQL's guide to retrieving results in chunks➚](https://www.postgresql.org/docs/17/libpq-single-row-mode.html).

### PostgreSQL cursors

Use [chunked results](#streaming-query-results) for a sequential scan. One query produces all the chunks.
Choose a PostgreSQL cursor when you want to run other statements on the same connection between batches,
change the batch size as you go, or stop early without reading the remaining rows.
Each `FETCH` is a separate SQL command and adds a round trip when executed synchronously.

The example lists active users after a previously processed ID, `last_id`.
The [cursor integration test](../test/integration/cursor.cpp) exercises this query across multiple batches.
Open a database transaction with `transaction()`. The default cursor lasts only for that transaction,
so `direct()` cannot keep it open between statements. Use `NO SCROLL` for forward-only reading.

```c++
auto tr = connection->transaction();
tr->execute( "DECLARE active_users NO SCROLL CURSOR FOR "
             "SELECT id, name FROM users WHERE active AND id > $1 ORDER BY id", last_id );

while( true ) {
   const auto batch = tr->execute( "FETCH FORWARD 100 FROM active_users" );
   if( batch.empty() ) {
      break;
   }
   for( const auto& [ id, name ] : batch.iter< int, std::string >() ) {
      process_user( id, name );
   }
   // Other statements on tr can run here before the next FETCH.
}

tr->execute( "CLOSE active_users" );
tr->commit();
```

Bind values in the query following [`DECLARE`](https://www.postgresql.org/docs/17/sql-declare.html) as usual.
For a dynamic cursor name, use [`connection->quote_identifier(name)`](Connection.md#quoting-identifiers)
and use the same quoted identifier in every command. Choose a name unique among open cursors in the session.

Each [`FETCH`](https://www.postgresql.org/docs/17/sql-fetch.html) returns an independent result that owns its rows.
A final batch can contain fewer than 100 rows. The next forward fetch returns an empty result.
To stop early, break out of the loop and [`CLOSE`](https://www.postgresql.org/docs/17/sql-close.html) the cursor.
This releases its resources while the transaction continues. Commit or rollback closes any remaining ordinary cursors.
Keep the transaction short, since it can retain a snapshot and locks while your application processes a batch.

**Positioning and savepoints.** [`MOVE FORWARD 10 FROM active_users`](https://www.postgresql.org/docs/17/sql-move.html)
advances past up to ten rows without returning them. Declare a cursor with `SCROLL` if you need `FETCH PRIOR`
or absolute positioning. Scrolling can add work, and re-reading rows can re-evaluate volatile functions.
[Rolling back to a savepoint](https://www.postgresql.org/docs/17/sql-rollback-to.html) closes cursors opened
after that savepoint. It neither rewinds earlier cursors nor reopens cursors closed since the savepoint.

**Holding a cursor across commit.** `DECLARE active_users NO SCROLL CURSOR WITH HOLD FOR ...` keeps the cursor
available in the same session after a successful commit. PostgreSQL can store the rows in memory or temporary files.
Rolling back the creating transaction still closes the cursor. Keep the same connection and explicitly close a held
cursor before returning that connection to a pool. The default [pool policy](Connection-Pool.md#resetting-sessions-on-checkout)
preserves session state, so a later borrower could otherwise fetch those rows.

**Nonblocking execution.** Use [nonblocking transaction control](#nonblocking-transaction-control) for transaction boundaries.
Submit each cursor command with `tr->send()` and drive [`try_get_result()`](#nonblocking-result-retrieval)
to completion before sending the next command, including after `DECLARE` and `CLOSE`.
For a forward fetch with a positive count, `std::nullopt` means the response is pending.
An engaged result with zero rows means you have reached the end.

## Terminating a Transaction

See [Recovery](Error-Handling.md#recovery) for how to distinguish a failed transaction, a closed connection and an uncertain commit.
After a [statement or lock timeout](Timeouts.md#errors-and-recovery), roll back the failed transaction or savepoint before continuing.

### Committing a Transaction

```c++
void tao::pq::transaction::commit();
```

Committing a top-level database transaction makes its changes available to other transactions under PostgreSQL's visibility rules. Committing a nested subtransaction releases its savepoint. Its changes become permanent when the top-level transaction commits, subject to the server's durability settings.

An [absolute deadline](Timeouts.md#one-deadline-for-a-request) that expires before submission of `COMMIT` or `RELEASE SAVEPOINT` causes `timeout_reached` and leaves the transaction current.
Clear or extend the deadline before calling `rollback()` if you want to reuse the connection.
Likewise, expiry before starting a transaction leaves the connection idle, and expiry before creating a savepoint leaves its parent current.
Finishing an idle direct transaction requires no server command and can succeed after expiry.

If an SQL error aborts a nested subtransaction, `child->commit()` throws `std::logic_error` without attempting `RELEASE SAVEPOINT`.
The child remains current. **Keep the child alive until rollback finishes.** Abandoning a child created with `subtransaction_start()` closes the whole connection. See [transaction destruction](#transaction-destruction).
To recover the parent, call `child->rollback()` or drive `child->rollback_start()` to completion.
If taoPQ attempts the release and it fails, the child is finished, the connection is closed and the original exception propagates.

PostgreSQL can check deferred constraints during `commit()`. If the server rejects the commit, the SQLSTATE exception retains its [structured diagnostics](Error-Handling.md#structured-diagnostics).
For example, a deferred unique constraint violation throws `tao::pq::unique_violation`. Inspect `e.diagnostics.constraint_name` in the commit handler even if the insert itself succeeded.

If an earlier SQL error left the transaction aborted, PostgreSQL can respond to `COMMIT` with the command tag `ROLLBACK`.
In this case, `commit()` throws [`tao::pq::commit_rolled_back`](Error-Handling.md#other-exceptions).
The rollback is confirmed and the transaction has ended. No separate `rollback()` call is needed.
Reuse the connection only after successful cleanup. A cleanup failure closes it and preserves `commit_rolled_back`.
See [transaction outcomes](Error-Handling.md#transaction-outcomes) for recovery after each phase.
This also applies to a transaction started by calling `subtransaction()` on a direct transaction.

If taoPQ attempts to send `COMMIT` and cannot determine the outcome, it throws [`tao::pq::transaction_outcome_unknown`](Error-Handling.md#taopqtransaction_outcome_unknown).
For example, PostgreSQL may have committed the changes before the connection failed or a [client-side wait timed out](Timeouts.md#client-side-waits).
An error response confirms rejection only if its non-localized severity is `ERROR` and it carries a
[well-formed SQLSTATE](Error-Handling.md#sql-errors) outside class `08` and code `40003`.
A valid code can confirm rejection even if taoPQ has no specific exception type for it.
A missing or malformed code leaves the outcome uncertain and the nested `tao::pq::error` preserves the libpq message.
If the [nested cause](Error-Handling.md#taopqtransaction_outcome_unknown) is a `tao::pq::sql_error`, its diagnostics remain available through `std::rethrow_if_nested()`. They do not establish whether the transaction committed.
The transaction object is finished and the connection is closed. A connection pool discards that connection.

**Do not retry an uncertain transaction blindly.** Check the operation's outcome on a new connection using an application-specific identifier, or use an idempotent operation that can safely be repeated.
taoPQ does not retry the transaction or send a subsequent rollback.

Once PostgreSQL has confirmed the outcome, a failure while consuming the rest of the response closes the connection and preserves the outcome.
For example, `commit()` returns normally after a confirmed commit even if the connection must be discarded.
Use the [transaction logging callbacks](Logging.md#failure-and-cleanup-events) to distinguish an uncertain outcome (`commit_outcome_unknown`) from a cleanup failure after confirmation (`commit_cleanup_failed`).

These rules apply to `commit()` on a top-level database transaction, including one created by `direct()->subtransaction()`.
Releasing a nested savepoint, executing manual `COMMIT` SQL and executing statements in autocommit mode do not use this exception classification.

Exceptions from notification handlers during commit are reported separately through [`connection->take_notification_exception()`](Notifications.md#asynchronous-notifications). They do not change the outcome of `commit()`.

### Aborting a Transaction

```c++
void tao::pq::transaction::rollback();
```

`rollback()` discards uncommitted database changes in the current transaction or savepoint.
On a [direct transaction](#direct-transactions), it ends the handle without sending SQL.
Do not rely on destruction to restore a parent. [Cleanup depends on how the child was created](#transaction-destruction).

Inside a database transaction, each nested subtransaction owns a PostgreSQL savepoint.
Explicit rollback and automatic rollback of a synchronously created savepoint issue [`ROLLBACK TO SAVEPOINT`➚](https://www.postgresql.org/docs/17/sql-rollback-to.html) followed by [`RELEASE SAVEPOINT`➚](https://www.postgresql.org/docs/17/sql-release-savepoint.html).
PostgreSQL keeps the target savepoint active after the first command. The second round trip releases it so repeated rollbacks do not accumulate savepoints.
After both commands succeed, you can continue using the parent transaction, even if an SQL error caused the child to abort.

If a top-level `ROLLBACK` or either savepoint command fails, taoPQ closes the connection and finishes the transaction object.
This applies even when there were no pending results. It skips the release if the rollback itself failed.
An explicit `rollback()` propagates the original exception. Automatic rollback reports the failure through [`transaction.destructor_rollback_failed`](Logging.md#logging) and preserves any exception already being unwound.

If automatic rollback fails or cannot start, taoPQ closes the connection before reporting the cleanup failure.
For example, releasing the last owner of a subtransaction during [notification delivery](Notifications.md#using-a-connection-during-notification-delivery) prevents rollback to its savepoint.
Closing the connection prevents a later commit of the parent transaction from including the child's changes.

If a database transaction or savepoint has unread query results, explicit and automatic rollback first drain the remaining results, including single rows and chunks. This can block until the query completes. If draining or the subsequent rollback fails, taoPQ closes the connection to prevent reuse of an unfinished transaction. Calling `commit()` with pending results throws `std::logic_error` and leaves the transaction available to finish reading or roll back.
Both `rollback()` and `rollback_start()` discard any provisional result retained by `try_get_result()`, even when libpq is already between commands.
One [deadline](Connection.md#timeouts) for synchronous rollback covers draining pending results, rolling back and releasing the savepoint when applicable.
If the absolute deadline has already passed, rollback requiring server work closes the connection immediately. Explicit rollback throws `timeout_reached`. Destructor rollback reports the failure through the usual cleanup callback.

## Transaction Ordering

Each connection tracks one current transaction at a time.
An unfinished child keeps its parent alive. When the child finishes, taoPQ restores the parent as current before releasing the child's references to the parent and the connection.
Keeping a finished child alive therefore retains neither the parent nor the connection.
Commit or roll back the innermost subtransaction before using its parent again.
Out-of-order use throws `std::logic_error`.
An out-of-order call to `commit()` or `rollback()` leaves the active transaction and its parents unchanged.
Both calls throw `std::logic_error` while pipeline mode is active, including on direct transactions.
For a database transaction or savepoint, they also reject an attempt to finish after a manual command has already ended the database transaction.

A failed precondition or a [deadline that expires before commit submission](#committing-a-transaction) leaves the transaction current.
Once a transaction finishes, its `connection()` returns an empty pointer. If finishing a child closed the connection, the restored parent refers to that closed connection.

### Transaction destruction

When the last owner releases an unfinished database transaction or savepoint, its creation method determines the cleanup, including during exception unwinding.

| Created with | Destructor behavior |
| --- | --- |
| `transaction()` or `subtransaction()` | Attempts [automatic rollback](#aborting-a-transaction), which can wait for pending results and server responses. |
| `transaction_start()` or `subtransaction_start()` | Closes the connection without draining results, sending rollback SQL or waiting for socket readiness. The pool discards the connection on return. |

Each child follows its own creation method. Abandoning a nonblocking savepoint closes the entire session, so even a synchronously created parent can no longer continue.
A synchronous savepoint inside a nonblocking transaction still attempts automatic rollback.

**Keep the parent alive while finishing a child or pipeline.** If a nonblocking operation releases the last owner of an unfinished database transaction or savepoint that needs rollback, taoPQ closes the connection without waiting, even for a synchronously created transaction.
This applies to `send()`, `set_single_row_mode()`, `set_chunk_mode()`, `try_get_result()`, pipeline setup, submission and cleanup, and nonblocking transaction, prepared statement and COPY operations.
It also applies during exception unwinding. For example, if parameter conversion releases the caller's last transaction owner and throws, `send()` propagates the conversion exception without attempting synchronous rollback.

Using `send()` leaves the transaction's normal destruction policy unchanged. For example, this transaction still rolls back on scope exit.

```cpp
{
   const auto tr = connection->transaction();
   tr->send( "SELECT $1", 42 );
   const auto value = tr->get_result().as< int >();
   // Use value here.
}
```

If a logging callback resets the last external owner during `send()`, the temporary owner held by `send()` keeps the transaction alive until submission ends. Releasing that owner closes the connection.
The synchronous `execute()` can still wait for automatic rollback when it releases its temporary owner.

You can explicitly finish either kind with `commit()`, `rollback()`, `commit_start()` or `rollback_start()`. Using synchronous queries on a transaction created with `transaction_start()` leaves its destruction policy unchanged.
Closing the connection reports [`transaction.abandoned`](Logging.md#failure-and-cleanup-events) when the destructor skips rollback to avoid waiting. Logging callbacks still run synchronously.

## Direct Transactions

Without an active transaction PostgreSQL works in ["autocommit"➚](https://www.postgresql.org/docs/current/sql-begin.html) mode.
This means that each statement is executed in its own internal transaction and a commit is implicitly performed at the end of the statement (if execution was successful, otherwise a rollback is done).
A "direct transaction" represents this concept in taoPQ.

On a direct transaction, `commit()` and `rollback()` both release the transaction object’s claim on the connection without sending SQL.
Neither can undo an autocommitted statement. You can usually let the object go out of scope instead.

Outside pipeline mode, keep the direct transaction alive from `send()` until you have read the complete response, including the final result of a [stream](#streaming-query-results).

```c++
auto tr = connection->direct();
tr->send( "SELECT $1", 42 );
const auto answer = tr->get_result().as< int >();
tr->commit();  // Optional. Releases the connection for the next transaction.
```

* With unread results, both `commit()` and `rollback()` throw `std::logic_error`. The transaction stays current so you can finish reading and try again.
* Destroying the last owner with unread results closes the connection without waiting for completion or requesting cancellation. This includes `connection->direct()->send( ... )` when the temporary is the only owner.
* In [manual pipeline mode](Pipeline.md#pipeline-mode), the pipeline owns queued responses. Destroying a direct transaction leaves the pipeline active. Read the results and synchronization markers and exit pipeline mode before explicitly finishing the transaction.

Opening a subtransaction from a direct transaction is possible and simply starts a normal transaction on the connection.

## Manual Transaction Handling

Prefer the transaction methods above. Manual SQL bypasses taoPQ's owner tracking. A manual `COMMIT` can leave a live C++ handle with no database transaction.
Reserve the `TAOPQ_` prefix for taoPQ's own savepoints. A manual savepoint with the same name can hide a managed one.

If you manage the session yourself, use `execute()` on the same connection for [`BEGIN`](https://www.postgresql.org/docs/current/sql-begin.html), [`COMMIT`](https://www.postgresql.org/docs/current/sql-commit.html) and [`ROLLBACK`](https://www.postgresql.org/docs/current/sql-rollback.html).
For nested work, use [`SAVEPOINT`](https://www.postgresql.org/docs/current/sql-savepoint.html), [`RELEASE SAVEPOINT`](https://www.postgresql.org/docs/current/sql-release-savepoint.html) and [`ROLLBACK TO SAVEPOINT`](https://www.postgresql.org/docs/current/sql-rollback-to.html).

## Accessing the Connection

Transactions and pipelines inherit `connection()` from `transaction_base`. Each call copies the current shared pointer.

```c++
auto tao::pq::transaction_base::connection() const noexcept
   -> std::shared_ptr< tao::pq::connection >;
```

For example, you can retain the connection to run another statement after commit.

```c++
const auto tr = connection->transaction();
const auto saved = tr->connection();
tr->commit();
// tr->connection() is now empty. saved still owns the connection.
saved->execute( "SELECT 1" );
```

After the transaction ends or the pipeline finishes, subsequent calls return an empty pointer.
A saved pointer keeps the connection object alive independently of the transaction. It neither extends the transaction nor prevents connection closure. Check `is_open()` for connection status.

## Related pages

- <a name="pipeline-mode"></a>[Pipeline Mode](Pipeline.md#pipeline-mode)
- <a name="pipeline-ownership"></a>[Pipeline ownership](Pipeline.md#pipeline-ownership)
- <a name="consuming-synchronization-markers"></a>[Consuming synchronization markers](Pipeline.md#consuming-synchronization-markers)
- <a name="opening-a-pipeline-after-streaming"></a>[Opening a pipeline after streaming](Pipeline.md#opening-a-pipeline-after-streaming)
- <a name="pipeline-flush-requests"></a>[Pipeline flush requests](Pipeline.md#pipeline-flush-requests)

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
