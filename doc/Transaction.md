# Transaction

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use a transaction to commit or roll back several statements together on one connection.
Include `<tao/pq.hpp>`, `<iostream>` and `<string>`. Start with an [idle connection](Connection.md#creating-a-connection) named `connection`.

> [!WARNING]
> If `commit()` throws, PostgreSQL may already have committed the changes.
> Check the [commit outcome](#top-level-commit-outcomes) before repeating a write.

```c++
const auto tr = connection->transaction();
tr->execute( "SET LOCAL TIME ZONE 'UTC'" );
const auto zone = tr->execute( "SHOW TIME ZONE" );
tr->commit();

std::cout << zone.as< std::string >() << '\n';
```

This prints `UTC`. The local setting expires when the [database transaction](https://www.postgresql.org/docs/current/tutorial-transactions.html) ends.
Use [`rollback()`](#aborting-a-transaction) to discard uncommitted changes.

[Choose a transaction type](#choosing-a-transaction-type) · [Start a transaction](#creating-transactions) · [Ownership](#ownership-and-lifetimes) · [Use a savepoint](#using-savepoints) · [Retry a transaction](#retrying-transactions) · [Synopsis](#synopsis)

## Choosing a transaction type

Use `execute()` for an independent statement and `transaction()` when several statements must succeed or fail together.
Within a database transaction, use `subtransaction()` to isolate work you may need to undo independently.

| What you need | What to use | Effect |
|---|---|---|
| Run one independent statement | [`connection->execute()`](Connection.md#executing-statements) | Normally commits on success. |
| Run independent statements on the same session | Repeat [`connection->execute()`](Connection.md#executing-statements) | Each normally commits separately. You can reuse the connection without a persistent handle. |
| Pass a transaction handle to a helper without starting a database transaction | [`connection->direct()`](#direct-transactions) | Sends no transaction control SQL. |
| Require a caller’s database transaction | [`tr.require_database_transaction()`](#requiring-a-database-transaction) | Checks the current handle without sending SQL. |
| Commit several statements together | [`connection->transaction()`](#creating-transactions) | Run the statements through the returned handle and commit explicitly. |
| Choose isolation, access or deferrability | [`connection->transaction(options)`](Connection.md#creating-a-database-transaction) | The settings apply to this database transaction. |
| Preserve earlier work if a statement fails | [`tr->subtransaction()`](#child-transactions) | Create the [savepoint](#using-savepoints) inside a database transaction before the statement. |
| Start a database transaction from a direct handle | [`direct->subtransaction()`](#child-transactions) | Starts a top-level database transaction. |
| Replay work after an eligible serialization failure or deadlock | [`retry_transaction()`](#retrying-transactions) | The whole operation must be safe to repeat. |
| Manage transaction boundaries yourself | [Manual transaction SQL](#manual-transaction-handling) | You must keep server state consistent with taoPQ's handles. |

With a pool, [borrow one connection](Connection-Pool.md#borrowing-connections) for work that must share a transaction or session. Separate `pool->execute()` calls can use different sessions.
[`pool->retry_transaction()`](Connection-Pool.md#retrying-a-transaction) checks out a connection for each attempt, so the session can change between attempts.

### When one statement is enough

To increment a counter, let PostgreSQL update the row and return its new value in one round trip.
This example assumes a unique `id` and a non-null integer `n`. If no counter matches, `as<int>()` throws [`result_error`](Result.md#expected-rows-and-columns).

```c++
const auto updated = connection->execute(
   "UPDATE counters SET n = n + 1 "
   "WHERE id = $1 RETURNING n", 1 ).as< int >();
```

A conditional `UPDATE` or `DELETE` can check a condition and change the matching rows in one statement.
Use [`INSERT ... ON CONFLICT`](Getting-Started.md#ignoring-a-duplicate) for an expected uniqueness conflict and [`RETURNING`](Result.md#reading-a-generated-id) to retrieve changed values.
Even a single statement may need an explicit transaction for a particular isolation level, transaction-local settings or a shared commit with other work.

### What the handle controls

All three kinds use `tao::pq::transaction`. The parent determines what `subtransaction()` creates.

| Handle | Created by | [`commit()`](#committing-a-transaction) | [`rollback()`](#aborting-a-transaction) |
|---|---|---|---|
| Direct | `connection->direct()` | Releases the handle without SQL. | Releases the handle. Earlier autocommitted changes remain. |
| Database transaction | `connection->transaction()` or a child of a direct handle | Commits the transaction. | Discards the transaction's changes. |
| Savepoint | A child of a database transaction or savepoint | Releases the savepoint. The parent can still roll back the changes. | Undoes changes since the savepoint and preserves earlier work. |

### Requiring a database transaction

When a helper relies on the caller to commit or roll back several changes together, check the handle before the first write.

```c++
void require_database_transaction() const;
```

The [reservation example](#replaying-a-reservation) checks before reducing the stock. With a direct handle in autocommit mode, that update could otherwise persist even if the insert failed.

<!-- source: example/transaction_retry/main.cpp -->
```c++
auto reserve( tao::pq::transaction& tr, const int quantity ) -> int
{
   tr.require_database_transaction();
   const auto updated = tr.execute(
      "UPDATE inventory SET available = available - $1 "
      "WHERE available >= $1 RETURNING available",
      quantity );
   const auto available = updated.optional< int >();
   if( !available ) {
      throw std::runtime_error( "Insufficient stock" );
   }
   tr.execute( "INSERT INTO reservations (quantity) VALUES ($1)", quantity );
   return *available;
}
```

The check accepts a current, healthy database transaction or savepoint, including a transaction managed by [`retry_transaction()`](#retrying-transactions).
It performs no database I/O and leaves the handle, connection and pending results unchanged, even on failure.

- A direct handle raises `std::logic_error`, even after a manual `BEGIN`. Pass a database transaction or savepoint instead.
- A finished or [non-current handle](#transaction-ordering), conflicting [protocol access](#ownership-during-other-operations), pending results or an aborted or missing database transaction also raise `std::logic_error`.
- If the connection is unavailable when checking the database state, the check raises `tao::pq::connection_error`.

The check applies only at the time of the call. The caller still controls completion and must handle failures.
If the helper needs its own rollback boundary, use [`subtransaction()`](#child-transactions).

### Choosing how to wait

The same transaction boundaries apply with synchronous and nonblocking calls.

| Operation | Synchronous | Nonblocking |
|---|---|---|
| Execute one statement | [`execute()`](#statement-execution) | [`execute_start()`](Event-Loop.md#running-one-statement) |
| Create a direct handle | [`direct()`](#direct-transactions) | `direct()` performs no server I/O. |
| Start a database transaction | [`transaction()`](#creating-transactions) | [`transaction_start()`](#nonblocking-control) |
| Start a child | [`subtransaction()`](#child-transactions) | [`subtransaction_start()`](#nonblocking-control) |
| Commit or release | [`commit()`](#committing-a-transaction) | [`commit_start()`](#nonblocking-control) |
| Roll back | [`rollback()`](#aborting-a-transaction) | [`rollback_start()`](#nonblocking-control) |

[Poll each attempt to completion](#driving-an-attempt). [Cleanup of an unfinished transaction](#transaction-destruction) depends on how you created it.
`retry_transaction()` is synchronous. In an event loop, the application [decides when to replay work and schedules each attempt](#application-managed-retries).

Use a [pipeline](Pipeline.md#transactions-and-synchronization) to reduce round trips, [stream results](#streaming-query-results) to consume rows incrementally or use [COPY](Bulk-Transfer.md#completing-the-transaction) for bulk transfers.
Pipeline synchronization and COPY completion do not commit an enclosing explicit transaction.

## Synopsis

<a id="working-with-a-transaction"></a>

### Transaction operations

| Method | Purpose | Important notes |
|---|---|---|
| [`direct()`](#direct-transactions) | Use autocommit | No transaction SQL |
| [`transaction()`](#creating-transactions) | Start on a connection | Waits for the server |
| [`require_database_transaction()`](#requiring-a-database-transaction) | Check a helper’s precondition | No database I/O |
| [`execute()`](#statement-execution) | Run a statement | Waits for a result |
| [`execute_start()`](Event-Loop.md#running-one-statement) | Run one statement without waiting | Poll the query attempt |
| [`stream_start()`](Event-Loop.md#streaming-a-query) | Stream one statement in chunks | Use `poll_next()` or [`co_await stream.co_next()`](Event-Loop.md#awaiting-stream-results) through completion |
| [`subtransaction()`](#child-transactions) | Isolate child work | Finish the child first |
| [`commit()`](#committing-a-transaction) | Accept changes | A savepoint release is provisional |
| [`rollback()`](#aborting-a-transaction) | Undo pending changes | Can drain unread results |
| [`retry_transaction()`](#retrying-transactions) | Replay a unit of work | Requires repeatable work |
| [`pipeline()`](#opening-a-pipeline) | Queue commands | Transfers command access |

<a id="operations-shared-with-pipelines"></a>

### Shared operations

Use these operations on a `transaction` or [`pipeline`](Pipeline.md#operations).

| Method | Purpose | Important notes |
|---|---|---|
| [`send()`](#sending-and-receiving) | Submit a statement | Keep the owner alive |
| [`has_pending_result()`](#pending-results) | Check whether a response is due | Does no I/O |
| [`get_result()`](#waiting-for-a-result) | Wait for a result | Starts a new relative timeout |
| [`try_get_result()`](#nonblocking-reads) | Check buffered input | `std::nullopt` while pending |
| [`set_chunk_mode()`](#streaming-query-results) | Read one or more rows per result | Supply a positive `rows_per_chunk` |
| [`connection()`](#accessing-the-connection) | Copy the shared owner | Empty after finish |

Use [`pipeline->consume_sync()`](Pipeline.md#consuming-synchronization-markers) to wait for and consume a synchronization marker.

### Reading this reference

Declarations use names from their class scope in `tao::pq`. Here `tr` is a transaction handle and `args...` stands for zero or more statement parameters.

**Ownership.** Keep the owner [alive throughout each call](Callbacks.md#lifetime-during-calls), including conversions and callbacks.
Only the [current owner](#transaction-ordering) can issue commands. A finished handle, an out-of-order call or conflicting [protocol access](Callbacks.md#callback-reentrancy) raises `std::logic_error` before the command is sent.

**Server operations.** See [SQL errors](Error-Handling.md#sql-errors) for exception types and diagnostics.
Blocking waits can throw `tao::pq::timeout_reached`, [transport and polling errors](Error-Handling.md#transport-failures), `std::invalid_argument` for an invalid polling status or an exception from a [custom polling callback](Error-Handling.md#application-exceptions).
[Commit](#top-level-commit-outcomes) has its own rules once submission begins.

## Creating Transactions

Call `connection->transaction()` on an idle connection. It sends `START TRANSACTION` and waits for confirmation.
The returned shared pointer owns the transaction, which keeps the connection alive.

<details class="custom-block details">
<summary><code>connection-&gt;transaction(options) → std::shared_ptr&lt;transaction&gt;</code></summary>

```c++
[[nodiscard]] auto transaction( transaction_options options = {} )
   -> std::shared_ptr< pq::transaction >;
```

</details>

Pass [`transaction_options`](Connection.md#creating-a-database-transaction) to set the isolation level, access mode or deferrability. Omitted settings use the session defaults.
On an idle connection an unknown mode or level throws `std::invalid_argument` before submission.
For event loops, use [`transaction_start()`](#nonblocking-control).

<a id="creating-a-child-transaction"></a>

### Child transactions

```c++
[[nodiscard]] auto subtransaction()
   -> std::shared_ptr< transaction >;
```

Call `tr->subtransaction()` on the current transaction to isolate work you may need to roll back.
It waits for confirmation. Finish the child before using its parent again.

A child of a direct transaction starts a top-level database transaction. Committing or rolling back that child returns control to the direct transaction.

Within a database transaction, each call to `subtransaction()` creates a savepoint. You can nest savepoints by calling `subtransaction()` on the child.

SQL logs show generated savepoint names such as `"TAOPQ_1"`. Do not rely on their exact values.
If the connection runs out of savepoint identifiers, `subtransaction()` throws `tao::pq::error` before sending the savepoint command.

<a id="construction-and-failure-guarantees"></a>

### Start failures

`connection->transaction()` and `direct->subtransaction()` start a database transaction and require an idle connection.
They reject an existing transaction opened with manual `BEGIN`. Creating a savepoint requires a parent in a valid, uncommitted database transaction.
Finish reading any pending results and exit pipeline mode before starting either kind of transaction.

An invalid state on an open connection throws `std::logic_error` before sending SQL. A closed connection raises `tao::pq::connection_error`.
If an [absolute deadline](Timeouts.md#one-deadline-for-a-request) prevents synchronous submission, taoPQ throws `tao::pq::timeout_reached`. The connection stays idle for a top-level start. A savepoint start leaves its parent current.
taoPQ prepares both rollback and release commands before registering a savepoint or sending SQL.
If a precondition fails or local preparation throws, the previous transaction remains current and any pending results remain available.

Once taoPQ attempts to send `START TRANSACTION` or `SAVEPOINT`, it requires a successful command result, the end of the response and the expected transaction state.
If any step fails, taoPQ closes the connection and propagates the original exception. No transaction object is returned and no rollback is attempted for an unconfirmed start.
A server rejection raises the corresponding SQL exception. A missing response, unexpected response or unexpected transaction state raises `tao::pq::error`.
An existing parent then refers to a closed connection. The pool discards the connection on return.

## Ownership and lifetimes

**Keep your own handle to each transaction you intend to use again.** Finish the innermost child and any outstanding operation before sending another command through its parent.

| Question | What to check |
|---|---|
| What keeps the C++ object alive? | [Shared owners](#shared-ownership), including children and active operations. |
| Has the handle finished? | [`tr->connection()`](#accessing-the-connection) returns an empty pointer after completion. |
| Can I send a command? | Check [which handle is current](#transaction-ordering), [who controls the protocol](#ownership-during-other-operations) and whether results are pending. |
| Is the connection open? | Check [`is_open()`](Session.md#checking-status). |
| What state does PostgreSQL report? | Check [`transaction_status()`](Session.md#checking-status). |
| When does a pool checkout end? | When the [last owner of the connection](#pool-checkouts) releases it. |

### Transaction ordering

When a transaction owns the connection, issue ordinary statements through the current handle. Each unfinished child keeps its parent alive and temporarily takes its place.

```text
connection
    └── parent transaction
            └── child savepoint
                    └── nested savepoint  ← current
```

Finish children from the inside out. For example, with one savepoint, use the child until it finishes, then resume through the parent.

```c++
const auto parent = connection->transaction();
const auto child = parent->subtransaction();

child->execute( "SELECT 1" );
child->commit();

parent->execute( "SELECT 2" );
parent->commit();
```

An out-of-order call throws `std::logic_error` and leaves the ordering unchanged.
Finishing a child restores its parent as current and releases the child's references to the parent and connection.
If finishing the child closed the connection, the restored parent refers to that closed connection.
See [commit](#committing-a-transaction) and [rollback](#aborting-a-transaction) for which failures finish the handle.

### Shared ownership

Copying a `std::shared_ptr` gives you another owner of the same transaction. Releasing one copy or leaving its scope triggers destruction only if it was the last owner.

```c++
auto tr = connection->transaction();
auto copy = tr;
tr.reset();

copy->execute( "SELECT 42" );
copy->commit();
```

Explicit completion takes effect immediately for every copy.

```c++
const auto tr = connection->transaction();
const auto copy = tr;
tr->commit();

// Both tr->connection() and copy->connection() are now empty.
```

Both `transaction` and `pipeline` retain their connection while active. The objects themselves are final, noncopyable and nonmovable.
[Serialize access to the connection](Connection.md#thread-safety) even when each thread has its own pointer.

If you have a reference to a handle of type `T` (`transaction` or `pipeline`), use `shared_from_this()` to obtain a `std::shared_ptr<T>` or `weak_from_this()` for a `std::weak_ptr<T>`.
On a const object, both pointers refer to `const T`. A weak pointer does not extend the handle’s lifetime.

<details class="custom-block details">
<summary>Copy, move and destruction of <code>transaction</code> and <code>pipeline</code></summary>

```c++
// transaction
~transaction();
transaction( const transaction& ) = delete;
transaction( transaction&& ) = delete;
void operator=( const transaction& ) = delete;
void operator=( transaction&& ) = delete;
```

```c++
// pipeline
~pipeline();
pipeline( const pipeline& ) = delete;
pipeline( pipeline&& ) = delete;
void operator=( const pipeline& ) = delete;
void operator=( pipeline&& ) = delete;
```

</details>

taoPQ controls construction and transaction ordering. To add behavior, wrap a factory-provided handle or pass a reference to a helper function.

### Accessing the connection

```c++
[[nodiscard]] auto connection() const noexcept
   -> std::shared_ptr< pq::connection >;
```

On an active transaction or pipeline, this copies the shared pointer to its connection. After the handle finishes, it returns an empty pointer.

| Transaction handle | `tr->connection()` | Can `tr` issue a new statement? |
|---|---|---|
| Current and ready | Nonempty | Yes |
| Parent with an active child | Nonempty | No, finish the child first. |
| Reserved by a nonblocking operation | Nonempty | No, complete the operation first. |
| Unfinished with a closed connection | Nonempty | No, obtain another connection. |
| Finished | Empty | No, the handle has ended. |

Saving the pointer keeps the connection object alive independently of the transaction. It cannot prevent closure or bypass transaction ordering.
For example, use the saved connection after a successful commit if it is still open.

```c++
const auto tr = connection->transaction();
const auto saved = tr->connection();
tr->commit();

// tr->connection() is empty. saved retains the connection.
if( saved->is_open() ) {
   saved->execute( "SELECT 1" );
}
```

[`is_idle()`](Session.md#checking-status) means `transaction_status()` reports `idle`. A direct handle can still own an idle connection, and taoPQ can still hold a result for delivery.
Finish outstanding work before submitting another command.

#### Pool checkouts

A transaction retains its [pool checkout](Connection-Pool.md#ownership-and-return) even when the caller uses a temporary connection pointer.

```c++
const auto tr = pool->connection()->transaction();
tr->execute( "SELECT 42" );
tr->commit();
```

The finished `tr` alone no longer occupies a slot. Saving another connection pointer extends the checkout.

```c++
const auto tr = pool->connection()->transaction();
const auto saved = tr->connection();
tr->commit();

// saved still holds the checkout.
```

### Ownership during other operations

Keep the parent handle if you plan to continue through it. The table assumes successful completion on an open connection.

| Operation | What it holds | When access returns |
|---|---|---|
| [Child transaction](#child-transactions) | Parent transaction | After child commit or rollback |
| [Pipeline](Pipeline.md#pipeline-ownership) | Connection, any parent transaction and command access | After `finish()` or successful exit during destruction |
| [Synchronous COPY](Bulk-Transfer.md#transfer-lifecycle) | Transaction guard | After transfer completion or cleanup |
| [Nonblocking COPY](Nonblocking-COPY.md#copy-ownership-and-recovery) | Transaction guard and exclusive protocol access | After transfer completion |
| [`execute_start()`](Event-Loop.md#running-one-statement) | Transaction and exclusive protocol access | When the query attempt finishes |
| [`stream_start()`](Event-Loop.md#streaming-a-query) | Transaction and exclusive protocol access | When the stream finishes |
| [Nonblocking prepared statement management](Prepared-Statements.md#nonblocking-prepared-statement-management) | Connection, any current transaction and exclusive protocol access | When the attempt finishes |
| [Transaction start or finish attempt](#nonblocking-control) | Transaction hierarchy and exclusive protocol access | On completion, through the new handle or the restored parent, if any |
| [Manual `send()`](#sending-and-receiving) | Pending results on the current owner | After consuming the response or [applicable rollback](#draining-and-failure) |

A completed attempt can release its references while still in scope. **Retain the transaction or pipeline** from `send()` through the complete response.
Abandoning an operation can close the connection. After a failure, [check the transaction state](Error-Handling.md#recovering-a-transaction-or-savepoint) even when protocol access has returned.

### Transaction destruction

When the last owner releases an unfinished handle, the following rules normally apply, including during exception unwinding.
Explicitly finish the transaction to observe cleanup errors.

| Unfinished handle | Destructor behavior |
|---|---|
| [Direct](#direct-transactions) without pending results | Releases its claim on the connection without SQL. |
| Direct with unread results | Closes the connection. |
| Database transaction started with `transaction()` or `direct->subtransaction()` | Attempts rollback. |
| Savepoint created with `subtransaction()` | Attempts rollback to the savepoint and release. |
| Database transaction started with `transaction_start()` or `direct->subtransaction_start()` | Closes the connection without waiting. |
| Savepoint created with `subtransaction_start()` | Closes the shared connection without waiting. The parent cannot continue. |

[Automatic rollback](#automatic-rollback) can block while draining pending results and waiting for server responses.
If rollback fails, taoPQ closes the connection, reports [`transaction.destructor_rollback_failed`](Logging.md#failure-and-cleanup-events) and preserves any exception being unwound.
When destruction skips a required rollback to avoid waiting, taoPQ closes the connection without draining or sending rollback SQL and reports [`transaction.abandoned`](Logging.md#failure-and-cleanup-events).
Logging callbacks still run synchronously. A pool discards a closed connection on return.
Destroying a finished handle requires no transaction cleanup.

### Mixing synchronous and nonblocking operations

Each transaction or savepoint has its own [destruction policy](#transaction-destruction), set when you create it. Later queries, including manual `send()`, leave that policy unchanged.
You can explicitly finish either kind with `commit()`, `rollback()`, `commit_start()` or `rollback_start()`.

| Created with | Later query, completed while you retain the handle | If you then release the last owner without finishing |
|---|---|---|
| `transaction()` | `execute()` | Attempts automatic rollback |
| `transaction()` | `execute_start()` | Attempts automatic rollback |
| `transaction_start()` | `execute()` | Closes the connection |
| `transaction_start()` | `execute_start()` | Closes the connection |

For example, a synchronous savepoint inside a nonblocking transaction still attempts automatic rollback.

> [!WARNING]
> If a nonblocking operation releases the last owner of a transaction or savepoint that needs rollback, taoPQ closes the connection to avoid waiting, even for a synchronously created parent.

These two snippets illustrate ownership at query submission. Both use a blocking transaction start. In an event loop, normally [drive `transaction_start()`](#driving-an-attempt) first.

```c++
// Keep tr to commit or roll back after polling query to completion.
const auto tr = connection->transaction();
auto query = tr->execute_start( "SELECT 42" );
```

```c++
// The query now holds the only reference to the transaction.
auto query = connection->transaction()->execute_start( "SELECT 42" );
```

In the second case, even successful query completion closes the connection because the unfinished transaction would require rollback.
The same last-owner rule applies during nonblocking stream, transaction, prepared statement and COPY cleanup, including during exception unwinding.
Even a successful [`pipeline->finish()`](Pipeline.md#finishing-a-pipeline) can release the last owner of an open database transaction and close the connection.
A pipeline created with `connection->pipeline()` has no parent transaction to roll back.

## Using savepoints

Use a savepoint when several changes belong together but earlier work should survive if this group fails.
[Create the child](#child-transactions) **before** the first statement you may need to undo. Once PostgreSQL has aborted the transaction, it is too late to create a savepoint.
Start from a database transaction. A child of a [direct handle](#direct-transactions) starts a top-level transaction instead.

| What should happen? | Approach |
|---|---|
| Ignore a specific duplicate | Consider [`INSERT ... ON CONFLICT`](Getting-Started.md#ignoring-a-duplicate). |
| Change a row only if a condition holds | Use a [conditional `UPDATE` or `DELETE`](#when-one-statement-is-enough). |
| Recover from one expected statement error | Run the statement through a savepoint. |
| Undo several related statements together | Run them through the same savepoint. |
| Discard all work | Finish any active child, then [roll back the parent transaction](#aborting-a-transaction). |
| Repeat the whole operation after an eligible conflict | Check [replay safety](#retrying-transactions). |

### What survives rollback

Suppose an account can exist without a public profile. Creating the profile and reserving its username must succeed together.

```text
Start transaction
    ├── Insert account
    ├── Create savepoint
    │       ├── Insert profile
    │       ├── Reserve username → already taken
    │       └── Roll back savepoint
    ├── Insert account preferences
    └── Commit transaction
```

The account and preferences survive. Rolling back the savepoint undoes the successful profile insert as well.
After a successful [release](#releasing-a-savepoint), the parent can still roll back the entire transaction.

Rollback cannot undo changes committed on another connection, sequence increments, changes to C++ variables or external effects such as files and messages.
It cannot retract rows already delivered to the application. Treat [streamed results](#streaming-query-results) and [COPY output](Bulk-Transfer.md#data-modifying-copy-readers) from writes as provisional until commit.

### Recovering from an expected conflict

Here `parent` is the current database transaction and the account already exists.
Assume `profiles(account_id)` and `usernames(name, account_id)` with an immediate unique constraint named `usernames_name_key` on `usernames.name`.
Include `<memory>` for `std::shared_ptr`.

```c++
bool create_profile(
   const std::shared_ptr< tao::pq::transaction >& parent,
   const int account_id,
   const std::string& name )
{
   const auto child = parent->subtransaction();
   try {
      child->execute(
         "INSERT INTO profiles (account_id) VALUES ($1)", account_id );
      child->execute(
         "INSERT INTO usernames (name, account_id) VALUES ($1, $2)",
         name, account_id );
   }
   catch( const tao::pq::unique_violation& e ) {
      if( ( e.diagnostics.table_name != "usernames" ) ||
          ( e.diagnostics.constraint_name != "usernames_name_key" ) ) {
         throw;
      }
      child->rollback();
      return false;
   }

   child->commit();
   return true;
}
```

The caller can continue through `parent` after either return value. `false` means the name was taken and rollback succeeded. `true` means both inserts are pending in the parent.
Check [structured diagnostics](Error-Handling.md#structured-diagnostics) so an unrelated uniqueness violation propagates, including when the server omits the identifying fields.

Keep savepoint creation and release outside the statement handler. Catch only errors you know how to recover from.
Let rollback and release failures propagate. Attempting to roll back an already finished child can hide the original error.

### Savepoint recovery decisions

Assume you retained the parent and the connection remains open unless the operation closes it.

| Situation | Child state | How to continue |
|---|---|---|
| Savepoint created or statement succeeded | Current | Continue through the child, then release or roll it back. |
| PostgreSQL rejected a statement | Aborted | Roll back the child before resuming the parent. |
| Local parameter conversion failed before submission | Normally unchanged | Correct the input or finish the child. |
| Result conversion failed after execution | The statement may already have changed data. | Check [transaction state](Session.md#checking-status) and decide whether to undo the changes. |
| Child release or rollback succeeded | Finished | Resume the parent. |
| Attempt to commit an aborted child | Still current | Roll back the child. No release was sent. |
| Release failed after submission | Finished | The connection closes. Discard it. |
| Rollback failed after it began | Finished | The connection closes, even if only the final release failed. |
| Unfinished child created with `subtransaction_start()` lost its last owner | Destroyed | The connection closes. The parent cannot continue. |

See [start failures](#start-failures), [checks before commit](#before-submission) and [rollback failures](#draining-and-failure) for local rejections, deadline expiry and protocol errors.

**Roll back explicitly when you intend to continue.** `child->rollback()` waits for recovery and reports errors.
[Automatic rollback](#automatic-rollback) of a synchronous child can help during exception unwinding, but its destructor suppresses cleanup errors.
A successful rollback normally requires both `ROLLBACK TO SAVEPOINT` and `RELEASE SAVEPOINT`. Consider the [cost of per-row recovery](Bulk-Transfer.md#choosing-a-bulk-transfer-strategy) before creating a savepoint for every row.

> [!IMPORTANT]
> Explicit or automatic savepoint rollback can restore a healthy parent before a serialization failure or deadlock reaches [`retry_transaction()`](#savepoints-and-automatic-retries). In that case the helper propagates the error without replay.

### Nonblocking savepoint recovery

Keep both parent and child alive. Handle failures from each start method and from [polling the attempt](#driving-an-attempt).

```text
parent->subtransaction_start() → Poll until the child is available
    ↓
Run statements through the child
    ├── Success            → child->commit_start()
    └── Expected SQL error → child->rollback_start()
    ↓
Poll the finish attempt to completion
    ↓
Resume the parent after successful cleanup
```

Before starting recovery, finish any active [stream](#stopping-a-stream-early), [pipeline](Pipeline.md#recovering-from-failures) or [COPY transfer](Nonblocking-COPY.md#stopping-a-transfer).
Allow [time for cleanup](Event-Loop.md#execution-and-cleanup-deadlines), including both rollback commands. [Abandoning a pending attempt](#abandoning-an-attempt) closes the connection.
If recovery fails, follow the [savepoint recovery decisions](#savepoint-recovery-decisions) before issuing another command.
For a conflict that requires a new transaction, [roll back the parent too](#restarting-after-savepoint-recovery).

## Statement Execution

[`tr->execute(statement, args...)`](Statement.md#execute) runs one statement in the current transaction or savepoint and waits for an owning [result](Result.md).

### Statement submission

[`execute()`](Statement.md#execute), [`execute_start()`](Event-Loop.md#running-one-statement), [`stream_start()`](Event-Loop.md#streaming-a-query) and [`send()`](#sending-and-receiving) accept the same [statement types](Statement.md#statement-types) and [parameters](Statement.md#positional-parameters).
Keep borrowed SQL and parameter storage alive and unchanged through the call.
The fixed parameter types must support [binding](Statement.md#parameter-types) and fit the [65,535-position limit](Statement.md#parameter-limits). Dynamic parameter lists contribute their actual sizes at runtime.

| Before submission | Exception |
|---|---|
| Invalid [statement text](Statement.md#text-arguments) or empty prepared name | `std::invalid_argument` |
| Pending response on a transaction or submission outside the active pipeline | `std::logic_error` |
| Too many positions after counting dynamic lists | `std::length_error` |
| Parameter conversion fails | The original exception |
| Deadline prevents `execute()` from submitting | `tao::pq::timeout_reached` |

These failures send no command and preserve any pending response. Arguments can already have been moved from and conversion side effects remain.
If libpq rejects submission, taoPQ throws `tao::pq::connection_error`. Check the connection before reuse.

### Statement outcomes

An empty query raises `tao::pq::error`. A server error raises the corresponding [SQL exception](Error-Handling.md#sql-errors).
In a failed database transaction, roll back the transaction or current savepoint before continuing.
If a synchronous wait is [interrupted](Connection.md#interrupted-synchronous-operations) before the response can be recovered, taoPQ closes the connection.
Losing the response does not establish whether an autocommitted write took effect.

On a connection or pool, `execute()` uses a temporary [direct transaction](#direct-transactions) for the duration of the call.
It releases the transaction’s claim on the connection when the call returns or throws.
`execute()` takes its [timeout](Connection.md#timeouts) before sending the statement and keeps it through result processing.

A [cancellation handle](Cancellation.md#query-cancellation) can be created on the connection before `execute()` or after `send()`.
If PostgreSQL reports cancellation, reading the response throws `tao::pq::query_canceled`.

In autocommit mode, PostgreSQL can finish a statement and then reject the implicit commit, for example when checking a deferred constraint.
In a pipeline, [an implicit commit can fail at synchronization](Pipeline.md#deferred-errors-at-synchronization).
Outside pipeline mode, `execute()` or the final `get_result()` throws the corresponding [SQLSTATE exception](Error-Handling.md#sqlstate) with its diagnostics.
This also applies to prepared statements and statements with `RETURNING`. Rows already received do not establish that the changes committed.
taoPQ consumes the rest of the response within the same deadline. After a complete error response the connection is ready for another command.
If taoPQ cannot finish draining the response, it closes the connection.

## Terminating a Transaction

After a failure, answer three questions separately.

1. **Did the transaction commit?** Check the [top-level commit outcome](#top-level-commit-outcomes). Connection status alone cannot tell you whether a write took effect.
2. **Can I reuse the connection?** Check [connection and transaction state](Error-Handling.md#connection-reuse-after-failure). Even a confirmed commit can leave a closed connection.
3. **Is it safe to repeat the operation?** Apply the [retry criteria](Error-Handling.md#retry-decisions) to the entire unit of work.

After a [statement or lock timeout](Timeouts.md#errors-and-recovery), [roll back the failed transaction or savepoint](#rollback-outcomes) before continuing.

### Committing a Transaction

Finish the current `tao::pq::transaction`.

```c++
void commit();
```

| Transaction | Effect |
|---|---|
| [Direct](#direct-transactions) | Releases the connection without SQL or a server wait, even after deadline expiry. |
| [Top-level database transaction](#top-level-commit-outcomes), including a child of a direct transaction | Sends `COMMIT` and waits for confirmation. PostgreSQL's visibility and durability rules apply. |
| [Savepoint](#releasing-a-savepoint) | Sends `RELEASE SAVEPOINT` and waits for confirmation. The parent can still roll back the changes. |

Keep the transaction [alive throughout the call](Callbacks.md#lifetime-during-calls).
Keep your own reference to the [parent transaction](#transaction-ordering). Otherwise its [destructor](#transaction-destruction) can run during `commit()`.

#### Before submission

`commit()` throws `std::logic_error` in the following cases. It sends no SQL and leaves ownership and pending results unchanged.

| Condition | Recovery |
|---|---|
| Transaction already finished | Start a new transaction if needed. |
| Another object is [current](#transaction-ordering) | Finish the innermost child, pipeline or [COPY transfer](Bulk-Transfer.md#completing-the-transaction) before using its parent. |
| [Protocol access unavailable](Callbacks.md#callback-reentrancy) | Finish the active operation or callback first. |
| Transaction [managed by the retry helper](#finishing-the-work) | Let the helper finish it. |
| Results pending on an open connection | Finish reading the response. |
| [Manual SQL](#manual-transaction-handling) ended the database transaction | Check the [destruction policy](#transaction-destruction) before releasing the handle. |
| Aborted savepoint | [Roll back the child](#releasing-a-savepoint). |

If the [absolute deadline](Timeouts.md#one-deadline-for-a-request) prevents submission of `COMMIT` or `RELEASE SAVEPOINT`, `tao::pq::timeout_reached` leaves the transaction current.
Clear or extend the deadline before committing or rolling back.

If the connection is already closed when either command needs to be sent, `commit()` finishes the transaction and throws `tao::pq::connection_error`.

<a name="rejected-commits"></a>

#### Top-level commit outcomes

These rules cover `commit()` and [`commit_start()` followed by polling](#reporting-a-nonblocking-commit) on a database transaction, including one started under a direct handle.
[Releasing a savepoint](#releasing-a-savepoint) and finishing a direct handle have different effects.

```text
Request commit
    ├── Local check fails → No COMMIT sent
    └── Submission begins
            ├── COMMIT confirmed     → Changes committed
            ├── ROLLBACK confirmed   → Changes discarded
            ├── Definitive rejection → Changes discarded
            └── No confirmation      → Outcome unknown
```

**The boundary is the attempt to send `COMMIT`.** Even a send failure can leave the outcome unknown.
Once submission begins, the transaction handle finishes on success or failure. While a nonblocking commit is pending, keep polling the same attempt.

| What happened | Committed? | Connection | Next step |
|---|---|---|---|
| [Local check](#before-submission) rejected the call | No commit sent | Unchanged | Correct the condition. If still current, commit or roll back as appropriate. |
| Connection already closed before submission | No commit sent | Closed | Release the handle and obtain another connection. |
| PostgreSQL confirmed `COMMIT` | Yes | Idle | Keep the result. |
| Confirmed `COMMIT` followed by [cleanup failure](#cleanup-after-confirmation) | Yes | Closed | Keep the result and obtain another connection. |
| `ROLLBACK` after an earlier error | No | Normally idle | On [`commit_rolled_back`](Error-Handling.md#taopqcommit_rolled_back), diagnose the earlier failure. |
| Definitive rejection, such as a deferred constraint violation | No | Normally idle | Inspect the [SQL exception](Error-Handling.md#structured-diagnostics) and assess replay safety. |
| [`transaction_outcome_unknown`](Error-Handling.md#taopqtransaction_outcome_unknown) | Unknown | Closed | [Reconcile the write](Error-Handling.md#reconciling-an-uncertain-write) on another connection. |

Cleanup failure also closes the connection after a confirmed rollback or rejection. An idle connection can still have a [direct owner](#direct-transactions).

> [!WARNING]
> **Do not call `rollback()` unconditionally when `commit()` throws.** The handle may already be finished. A second exception can hide the original failure, and rollback cannot undo a confirmed commit.
> Handle [local rejections](#before-submission) separately from [outcomes after submission](Error-Handling.md#transaction-outcomes).

#### Uncertain outcomes

An error response confirms rejection only if its non-localized severity is `ERROR` and it carries a
[well-formed SQLSTATE](Error-Handling.md#sql-errors) outside class `08` and code `40003`.
A valid code can confirm rejection even if taoPQ has no specific exception type for it.

For an uncertain outcome, the [nested cause](Error-Handling.md#taopqtransaction_outcome_unknown) preserves the original failure, including exceptions from custom polling.
A missing or malformed SQLSTATE nests `tao::pq::error` with the libpq message. A nested `tao::pq::sql_error` retains its diagnostics but cannot establish the outcome.

#### Cleanup after confirmation

For a top-level `COMMIT`, taoPQ first classifies the server response, then consumes the rest of the response and checks that the connection is idle.
If this cleanup fails, taoPQ closes the connection and reports [`transaction.commit_cleanup_failed`](Logging.md#failure-and-cleanup-events). The caller still receives the confirmed outcome.

| Response already received | What the caller observes after cleanup fails |
|---|---|
| `COMMIT` | Normal return from `commit()` or `true` from the finish attempt |
| `ROLLBACK` | `tao::pq::commit_rolled_back` |
| Definitive rejection | The original SQL exception with its diagnostics |

No further rollback is needed. Check `is_open()` before reuse. A [pool discards a closed connection](Connection-Pool.md#reuse-checks) on return.
A `ROLLBACK` tag in response to `COMMIT` differs from an [explicit rollback](#rollback-outcomes), which must complete all cleanup steps.

[Notification handler exceptions](Notifications.md#asynchronous-notifications) are available through `connection->take_notification_exception()` and do not change the outcome.

#### Releasing a savepoint

**Aborted child.** No release is attempted. Keep the child alive and call `child->rollback()` or drive `child->rollback_start()` to completion.
Abandoning a child created with `subtransaction_start()` closes the connection.

**Failed release attempt.** The child finishes and the connection closes. Any surviving parent refers to the closed connection.
The original exception propagates, including [SQL errors](Error-Handling.md#sql-errors), [transport and polling errors](Error-Handling.md#transport-failures), [custom polling exceptions](Error-Handling.md#application-exceptions) and `tao::pq::timeout_reached` for a wait timeout.
An invalid polling status raises `std::invalid_argument`. A missing or unexpected response or unexpected transaction state raises `tao::pq::error`.

### Aborting a Transaction

Discard pending changes in the current transaction or savepoint.

```c++
void rollback();
```

#### Rollback outcomes

These outcomes apply to `rollback()` and [`rollback_start()` followed by polling](#nonblocking-control). A finished handle cannot be used to retry rollback.

| What happened | Handle | Connection and next step |
|---|---|---|
| [Local precondition](#before-rollback) rejected rollback | Unchanged | Resolve the ownership or protocol conflict first. |
| [Direct handle](#direct-transactions) released | Finished | No SQL was sent. Earlier autocommitted changes remain. |
| Top-level `ROLLBACK` succeeded | Finished | The session is idle. Start new work through the current owner. |
| `ROLLBACK TO SAVEPOINT` and `RELEASE SAVEPOINT` succeeded | Finished | [Resume the parent](#savepoint-recovery-decisions). |
| Draining pending results failed | Finished | Closed. Obtain another connection. |
| [Deadline expired](Timeouts.md#deadlines-during-transaction-completion) during required synchronous rollback | Finished | Closed, even if rollback SQL had yet to be sent. |
| Rollback command failed after submission | Finished | Closed. No subsequent release is attempted. |
| Release failed after rollback to a savepoint | Finished | Closed. The parent cannot continue. |

PostgreSQL [keeps the target savepoint](https://www.postgresql.org/docs/17/sql-rollback-to.html) after rollback. The second round trip [releases it](https://www.postgresql.org/docs/17/sql-release-savepoint.html).
A finished handle returns an empty pointer from `connection()`. Keep a separate owner of the parent if you need it afterward.

#### Before rollback

`std::logic_error` leaves ownership and pending results unchanged if the handle is finished, out of order, managed by the retry helper or blocked by another protocol operation.
On an open connection, unread results on a direct transaction or a database transaction already ended by manual SQL also prevent rollback.

#### Draining and failure

An active [`query_stream`](Event-Loop.md#streaming-a-query) reserves the connection. Finish the stream before requesting rollback. For an active COPY transfer, [complete COPY cleanup](Bulk-Transfer.md#stopping-early-and-recovering-from-failures) first.
For a database transaction or savepoint with a manual `send()` pending, explicit or automatic rollback can wait until the query completes. It discards any provisional result retained by `try_get_result()` and drains unread rows, chunks and errors without cancelling the query.
One [deadline](Connection.md#timeouts) covers draining and both savepoint commands when applicable.

**Once rollback begins, it finishes the handle even on failure.** If draining or a command fails, taoPQ closes the connection and propagates the original exception. A failed rollback skips release. Any surviving parent now refers to a closed connection.

* If server work is required, an expired deadline closes the connection and throws `tao::pq::timeout_reached`, even before submission.
* If the connection is already closed and rollback needs SQL, it throws `tao::pq::connection_error`. Encountering active COPY while draining raises `std::logic_error`.
* Rollback commands can raise [SQL or wait errors](#reading-this-reference). A missing or unexpected command response or transaction state raises `tao::pq::error`.

#### Automatic rollback

[Cleanup depends on how the transaction was created](#transaction-destruction).
If automatic rollback fails or cannot start, taoPQ closes the connection, reports [`transaction.destructor_rollback_failed`](Logging.md#logging) and preserves any exception being unwound.
For example, releasing the last owner of a savepoint during [notification delivery](Notifications.md#using-a-connection-during-notification-delivery) can prevent rollback. Closing the connection keeps the parent from committing that child's changes.

## Direct Transactions

Use `connection->direct()` to hold command access without starting a database transaction.

```c++
[[nodiscard]] auto direct() -> std::shared_ptr< pq::transaction >;
```

This connection method sends no SQL and does not wait for the server. An existing owner or conflicting protocol access throws `std::logic_error` without replacing the owner.
Outside a database transaction and pipeline mode, PostgreSQL [commits each successful statement automatically](https://www.postgresql.org/docs/current/sql-begin.html).
In a pipeline, [synchronization points](Pipeline.md#transactions-and-synchronization) normally delimit implicit transactions.

On a direct transaction, `commit()` and `rollback()` both release the transaction object’s claim on the connection without sending SQL.
Neither can undo an autocommitted statement. You can usually let the object go out of scope instead.

Keep the direct transaction alive from `send()` until you have read the complete response, including the final result of a [stream](#streaming-query-results).

```c++
auto tr = connection->direct();
tr->send( "SELECT $1", 42 );

const auto answer = tr->get_result().as< int >();
tr->commit();  // Optional. Releases the connection.
```

* With unread results, both `commit()` and `rollback()` throw `std::logic_error`. The transaction stays current so you can finish reading and try again.
* Destroying the last owner with unread results closes the connection without waiting for completion or requesting cancellation. This includes `connection->direct()->send( ... )` when the temporary is the only owner.

A [child of a direct transaction](#child-transactions) starts a top-level database transaction.

## Retrying Transactions

Before using `retry_transaction()` on a connection or pool, answer two questions.

* **Is the [entire operation safe to repeat](#replay-safety)?** Only your application can decide.
* **Will taoPQ [retry this failure](#failure-and-replay-rules)?** The helper checks the exception, the transaction state and the retry limits. [Savepoint recovery](#savepoints-and-automatic-retries) can change the answer.

By default the helper makes up to three attempts, including the first. Set `max_attempts = 1` for automatic transaction management without replay.

[Runnable example](#replaying-a-reservation) · [Options and ownership](#options-and-ownership) · [Deadline](#retry-deadline) · [Failure and replay](#failure-and-replay-rules) · [Retry callback](#retry-callback)

<details class="custom-block details">
<summary><code>conn-&gt;retry_transaction(f, options) → work result</code></summary>

```c++
template< internal::retry_callable F >
auto retry_transaction(
   F&& f, transaction_retry_options options = {} );
```

</details>

Each attempt starts a new top-level database transaction, calls `f` and commits if the function returns normally.
After a confirmed commit, the helper returns `void` for a void callable or the [work value](#callable-and-result-lifetime) with top-level `const` and `volatile` removed.
The value returned by `f` is provisional until commit succeeds.
Ordinary `execute()`, `transaction()` and `commit()` calls never opt you into retries.

Finish the transaction's work before `f` returns. If a coroutine needs to suspend during the transaction, [manage retries in the application](#application-managed-retries).

### Replay safety

First check whether [one SQL statement](#when-one-statement-is-enough) can do the work.
If you need a replayable transaction, check what each attempt reads, changes and returns.

| What to check | How to prepare for replay |
|---|---|
| Database reads | Repeat all reads and decisions that determine what to write. |
| Local state | Initialize attempt-specific variables inside the callable. |
| Captures and input | The same callable runs again. Reset mutable state and make consumed input available again. |
| External effects | Defer actions such as sending email until the helper returns or make them safe to repeat. |
| Other connections | Rollback cannot undo writes on another connection. |
| Pooled sessions | [Choose where to retry](Connection-Pool.md#retrying-a-transaction) if the work depends on session state. |
| PostgreSQL sequences | Allow for gaps. Sequence increments survive rollback. |
| Results | Prefer [owning values](#callable-and-result-lifetime) that remain valid after the attempt ends. |

Deferring an external action until commit prevents a failed attempt from triggering it. It cannot guarantee exactly-once delivery. The application could stop between commit and delivery.

Here `conn` is an idle [connection](Connection.md#creating-a-connection). Suppose at least one member must remain on call for each shift. The table `on_call` has primary key `(shift_id, member_id)`.
For this approach to work, every operation that removes a member must enforce the rule under [serializable isolation](https://www.postgresql.org/docs/17/transaction-iso.html#XACT-SERIALIZABLE).
Otherwise two members could each see the other on duty and both leave.

<!-- source: test/integration/retry_transaction.cpp -->
```c++
using tr_ptr = std::shared_ptr< tao::pq::transaction >;

const auto leave_shift =
   [ shift = 7, member = 42 ]( const tr_ptr& tr ) {
      const auto count = tr->execute(
         "SELECT count(*) FROM on_call "
         "WHERE shift_id = $1",
         shift );
      if( count.as< long long >() < 2 ) {
         return false;
      }

      const auto deletion = tr->execute(
         "DELETE FROM on_call "
         "WHERE shift_id = $1 AND member_id = $2",
         shift,
         member );
      return deletion.rows_affected() == 1;
   };

const bool removed = conn->retry_transaction(
   leave_shift,
   { .transaction = { .isolation = tao::pq::isolation_level::serializable } } );
```

If two members try to leave a two-person shift concurrently, PostgreSQL can reject one transaction.
On retry, `leave_shift` counts again and can decide to keep the last member on duty.
The caller receives `true` only after a confirmed removal. A result of `false` means no row was removed, either because too few members remained or because the member was absent.
Notify the member of a removal only if the call returns `true`.

### Replaying a reservation

[Run the transaction_retry example](../example/README.md#transaction-replay) to see a rollback and replay on one connection.
On each attempt, the [retry callback](../example/transaction_retry/main.cpp) calls [`reserve( *tr, 3 )`](#requiring-a-database-transaction) to subtract three items from stock and insert a reservation.
The update uses [`optional< int >()`](Result.md#expected-rows-and-columns) because it returns the remaining quantity only if enough stock is available. An empty result means insufficient stock.

On the first attempt, a PostgreSQL `RAISE EXCEPTION` after both writes simulates a serialization failure (`40001`) without a competing transaction.
PostgreSQL marks the transaction failed. The helper rolls it back, calls [`on_retry`](#retry-callback) and runs the entire callable again.

| State | After the first rollback | After the second attempt commits |
|---|---|---|
| C++ attempt counter | 1 | 2 |
| Available items | 10 | 7 |
| Reservations | 0 | 1 |

The counter survives rollback, so the example triggers the error only once. The helper returns the remaining quantity only after commit. The program then reads each table with `as< int >()`, which requires exactly one row. It verifies that seven items remain and the single reservation covers three items.

The temporary tables belong to the session that created them before the retry loop. With a pool, [borrow once and retry on that connection](Connection-Pool.md#retrying-a-transaction). Calling `pool->retry_transaction()` directly could switch sessions between attempts.

### Options and ownership

Include `<tao/pq.hpp>` for the complete retry API. The options aggregate is also available in `<tao/pq/transaction_retry_options.hpp>`.

Pass `transaction_retry_options` as the second argument or omit it to use all defaults.

| Option | Type | Default |
|---|---|---|
| `max_attempts` | `std::size_t` | `3`, including the first attempt |
| `transaction` | [`transaction_options`](Connection.md#creating-a-database-transaction) | Session defaults |
| `on_retry` | [Retry callback](#retry-callback) | Empty |
| `deadline` | [Optional steady clock time point](#retry-deadline) | `std::nullopt` |

* Setting `max_attempts` to zero throws `std::invalid_argument` before checkout or transaction creation.
* Each attempt starts with the same `transaction` options. Omitted settings inherit the defaults of the session used for that attempt. These can differ across pool checkouts.
* An unknown `transaction.isolation` or `transaction.access` value throws `std::invalid_argument` when starting the transaction, before sending `START TRANSACTION` or calling the transaction body. A pool checkout can already have taken place.
* The [retry deadline](#retry-deadline) has type `std::optional<std::chrono::steady_clock::time_point>` and limits all attempts together. By default the helper applies no additional time limit.

#### Callable and result lifetime

* Options are passed by value. Passing an lvalue copies the options and its callback. Changing the original options during execution leaves the active call unchanged.
* The helper borrows the work callable for the synchronous call and invokes the same object as an lvalue each time. Move-only callables are supported. Captured state persists across attempts.
* The argument is a borrowed `const std::shared_ptr< tao::pq::transaction >&`. You may copy the pointer during the invocation. Release all copies before returning, including any held by child operations. Do not retain a pool checkout obtained through the transaction.
* Return `void` or a value that can be moved and destroyed without throwing. References and potentially throwing moves are rejected at compile time. Move-only values and `tao::pq::result` work. A failed commit discards the provisional value. Pointers and views must still refer to live storage after the attempt ends.
* On both connections and pools, `retry_transaction()` rejects a directly returned [`tao::pq::task<T>`](Event-Loop.md#composing-attempts-with-coroutines) at compile time, including `task<void>`. The helper would commit before the caller could start the task, and a reference to the transaction argument could dangle.

`connection::retry_transaction()` keeps the same connection alive throughout the call. The [usual start conditions](#start-failures) apply. It never reconnects.
[`connection_pool::retry_transaction()`](Connection-Pool.md#retrying-a-transaction) keeps the pool alive, borrows a connection for each attempt and releases its checkout before calling `on_retry`.
A later attempt can use another session. Check [which prerequisites to establish on each attempt](Connection-Pool.md#session-state-across-attempts).

<a id="one-deadline-across-attempts"></a>

### Retry deadline

**Without a retry deadline**, the helper leaves the [connection deadline](Connection.md#timeouts) under your control. If the work changes or clears it, the helper does not restore the previous setting.

**With a retry deadline**, all attempts share one time limit. On a connection, the earlier of the supplied deadline and any existing connection deadline applies. The helper restores the previous setting on return or exception.

For example, pass the same `leave_shift` function to a pool and allow two seconds for up to five attempts, including checkout and backoff.
The callback uses `std::min` from `<algorithm>` and `std::this_thread::sleep_until` from `<thread>`.

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 2s;

const auto backoff =
   [ deadline ]( std::size_t, const tao::pq::sql_error& ) {
      const auto now = std::chrono::steady_clock::now();
      std::this_thread::sleep_until(
         std::min( deadline, now + 10ms ) );
   };

const bool removed = pool->retry_transaction(
   leave_shift,
   { .max_attempts = 5,
     .transaction = { .isolation = tao::pq::isolation_level::serializable },
     .on_retry = backoff,
     .deadline = deadline } );
```

* On a pool, every attempt uses [`connection(deadline)`](Connection-Pool.md#checkout-with-a-deadline) with the original time point. Establishment, reset and initialization consume the same budget. The pool releases the checkout before backoff.
* With a retry deadline, `set_deadline()` can shorten the limit for the current attempt. A later time point is capped at the shared limit and `reset_deadline()` restores that limit. The same protection applies to the direct connection during `on_retry`. Each new attempt starts with the shared limit.
* The relative [operation timeout](Connection.md#timeouts) still applies independently. The helper gives no extra time to commit, roll back or retry.
* Checks are cooperative. The helper checks before starting work, before commit and around `on_retry`. It cannot interrupt application code or blocking libpq calls. Manage waits for nonblocking operations yourself.

### Failure and replay rules

Only `tao::pq::serialization_failure` (`40001`) and `tao::pq::deadlock_detected` (`40P01`) can trigger automatic replay.

| Failure | Eligible for replay? |
|---|---|
| Either exception escapes the work | Yes, if the managed transaction is still failed and rollback succeeds. |
| PostgreSQL rejects `COMMIT` with either error | Yes. PostgreSQL confirmed rejection and ended the transaction. |
| Either exception escapes after savepoint rollback restored a healthy parent | No. |
| Another connection throws either exception while the managed transaction remains healthy | No. |
| Checkout, initialization or transaction start fails | No. |
| [Commit outcome unknown](Error-Handling.md#taopqtransaction_outcome_unknown) | Never, even with either exception nested. |
| Other SQL errors or application exceptions | No. |

For a failure during work, the helper must regain [exclusive ownership and command access](#finishing-the-work) before rollback.
A retry also requires a usable connection or another pool checkout, a remaining attempt and time left under the [retry deadline](#retry-deadline).

**Catching an exception during work.** If you log a serialization failure or deadlock, use `throw;` to preserve the original exception. Replay remains possible while the managed transaction is still failed.
Throwing an unrelated exception instead prevents replay. If you suppress the error and return with the transaction still failed, the helper attempts to commit and can receive [`commit_rolled_back`](#committing-a-transaction) without replay.

#### Savepoints and automatic retries

The helper checks the parent transaction **when the exception reaches it**. Even without a `catch` block, a synchronous savepoint can restore a healthy parent during stack unwinding.

Suppose `conn` is idle and `account` identifies an existing account. Consider what happens if a concurrent update causes the `UPDATE` to throw `serialization_failure`.

```c++
conn->retry_transaction(
   [ account ]( const auto& tr ) {
      tr->execute(
         "INSERT INTO audit_log (account_id) VALUES ($1)",
         account );

      const auto child = tr->subtransaction();
      child->execute(
         "UPDATE accounts SET balance = balance + 1 "
         "WHERE id = $1", account );
      child->commit();
   },
   { .transaction = { .isolation = tao::pq::isolation_level::serializable } } );
```

1. The exception leaves the lambda. Destruction of `child` rolls back the savepoint.
2. If that rollback succeeds, the parent is healthy and still contains the audit insertion.
3. Because the exception escaped, the helper rolls back the parent too, undoing the insertion. After successful cleanup it propagates the original exception without calling `on_retry`.

The same rules apply to a deadlock.

| What happens during the work | What the helper does |
|---|---|
| A statement fails directly on the parent, including after a successful savepoint release | Can retry if the eligible exception escapes and the parent remains failed until cleanup. |
| The child rolls back successfully during unwinding or you explicitly roll it back and rethrow | Rolls back the healthy parent and propagates the exception without replay. |
| You roll back the child successfully, handle the error locally and return normally | Attempts to commit the remaining work. Any commit failure is evaluated separately. |

Keep [savepoints](#using-savepoints) narrow. Use them for errors you can resolve locally, such as a violation of a specific expected constraint.
Where practical, run statements that should trigger whole-transaction replay directly on the managed transaction.
If you need to repeat the whole transaction even after savepoint recovery, [manage that retry decision yourself](Error-Handling.md#retry-decisions).

#### Before work begins

| Failure | Behavior |
|---|---|
| Zero `max_attempts` | Throw `std::invalid_argument` even if the deadline has expired. |
| Deadline expired before the first attempt | Throw `timeout_reached` without checkout, SQL or work callback. |
| Checkout, initialization or transaction start fails | Propagate immediately, before invoking the work. |

#### During execution and retry

| Failure | Behavior |
|---|---|
| Deadline expires after start or the work returns after expiry | Skip any remaining work and commit submission. Attempt rollback under the same deadline. If rollback also times out, the connection closes and [`rollback_failed`](Error-Handling.md#taopqrollback_failed) carries both `timeout_reached` exceptions. |
| Eligible error during work | The helper rolls back the managed transaction, then retries if attempts remain. |
| PostgreSQL rejects the commit with an eligible error | The transaction has ended. Retry if attempts remain. If cleanup closed the connection, only the pool can retry on another checkout. |
| Eligible failure after successful cleanup, no attempts left | Propagate the original SQL exception even if time has also run out. |
| Otherwise eligible retry, deadline reached before or during `on_retry` | Throw `timeout_reached` with the SQL error [nested](Error-Handling.md#retry-decisions). Skip the callback if time has already run out. Skip the next attempt in either case. |
| `on_retry` throws | Propagate the callback exception even if the deadline has passed. |

#### Final outcomes

| Outcome | Behavior |
|---|---|
| Commit confirmed | Return success even after expiry. Discard the connection if subsequent cleanup fails. |
| [Uncertain commit](Error-Handling.md#taopqtransaction_outcome_unknown) | Propagate immediately, even when the nested exception would otherwise qualify. |
| Other exceptions, including cancellation, timeouts, constraint violations and `commit_rolled_back` | Clean up any remaining transaction and propagate without replay. |

If rollback fails, the connection closes and retries stop. Which exception reaches the caller depends on who attempted rollback.

* If the helper explicitly rolls back the managed transaction and rollback fails, [`rollback_failed`](Error-Handling.md#taopqrollback_failed) preserves the original and rollback exceptions separately. The helper skips `on_retry`.
* If a synchronous savepoint destructor fails during [automatic rollback](#automatic-rollback), it logs the cleanup failure and preserves the exception already unwinding.

#### Retry callback

`on_retry` has type `std::function<void(std::size_t, const sql_error&)>`.
Use a synchronous callback. A [returned task is discarded](Callbacks.md#callbacks-and-coroutines).
The helper calls `on_retry` only for a scheduled retry, synchronously after cleanup and before the next checkout or transaction start. The callback cannot make an ineligible failure eligible.
It receives the one-based number of the failed attempt and a reference to the exception valid for the callback only.
Copy any diagnostics you need later. Throwing from `on_retry` stops the loop and propagates that exception.
There is no built-in delay. Use the callback for logging or [backoff within the shared deadline](#retry-deadline).

#### Finishing the work

The helper owns the top-level transaction. Calling its `commit()` or `rollback()` inside the work throws `std::logic_error`.
You can use savepoints, COPY and pipelines. Finish them and read all pending results before returning.
Returning with another owner of the managed transaction throws `std::logic_error`. An unfinished child transaction or pipeline can prevent rollback and force the connection to close.
Do not issue manual transaction control SQL or change the transaction through the native pointer. These operations bypass the ownership checks.

See [Retry decisions](Error-Handling.md#retry-decisions) for application-specific conflicts and uncertain outcomes.

## Query and pipeline I/O

<a id="sending-and-receiving-separately"></a>

### Sending and receiving

Use `send()` on a transaction or pipeline to submit a statement without waiting for a response.

<details class="custom-block details">
<summary><code>tr-&gt;send(statement, args...) → void</code></summary>

```c++
template< statement_type S, typename... As >
   requires internal::statement_parameters< As... >
void send( S&& statement, As&&... as );
```

</details>

The [statement types, parameter limits and submission failures](#statement-submission) are shared with `execute()`. A successful return means libpq accepted the command. It may still need [flushing](Event-Loop.md#event-loop).
If a later submission fails locally, [decide whether to synchronize the partial group](Pipeline.md#partially-submitted-groups) before sending a pipeline sync.

#### Pending results

```c++
[[nodiscard]] auto has_pending_result() const noexcept -> bool;
```

On a transaction or pipeline, `has_pending_result()` reports whether a response to `send()` or a pipeline synchronization marker remains to be read on that handle.
It stays true between chunks and while [`try_get_result()`](#nonblocking-reads) returns `std::nullopt`.
It does no I/O. Use `try_get_result()` to check whether a result is ready.

A terminal response, including a complete SQL error, removes that command from the pending results.
In a pipeline, [skipped commands and markers](Pipeline.md#recognizing-command-completion) still count. Check [`needs_sync()`](Pipeline.md#consuming-synchronization-markers) separately.

The predicate excludes work owned by a separate attempt or stream. It returns false once rollback takes over the response, the handle finishes or the connection closes.

#### Waiting for a result

```c++
[[nodiscard]] auto get_result() -> result;
```

Keep the owner alive. Call `get_result()` to wait for the next `result` or [`try_get_result()`](#nonblocking-reads) to check buffered input.
Outside pipeline mode, consume the result before sending the next statement on that connection. In a pipeline, [match each result to its command or marker](Pipeline.md#matching-results-to-commands).
You can reuse the [SQL buffer](Statement.md#statement-types) as soon as `send()` returns, even before calling `sync()` on a pipeline.

**Result and errors.** Each successful read returns one owning [result](Result.md#result-status). Both retrieval methods throw `std::logic_error` if no command or marker is pending on an open connection. Reading from a closed connection raises `tao::pq::connection_error`.
A complete statement error consumes that response and raises the corresponding [SQL exception](Error-Handling.md#sql-errors). An empty query or a missing expected result raises `tao::pq::error`.
See [statement outcomes](#statement-outcomes) for autocommit and [pipeline recovery](Pipeline.md#recovering-from-failures) for queued work.

**Deadline.** Each call to `get_result()` or [`consume_sync()`](Pipeline.md#consuming-synchronization-markers) starts a fresh relative timeout and uses the connection's absolute deadline if one is set.
`send()` and `try_get_result()` leave deadlines to the application. An expired connection deadline on a subsequent blocking retrieval closes the connection with pending work, including between chunks and before a pipeline synchronization marker.

If the polling callback throws while `get_result()` is waiting for the next result, the transaction or pipeline still owns the pending query.
When the connection remains open and no part of that result has been consumed, you can replace the callback and call `get_result()` again without resending the statement.
Timeouts and failures while draining a response still close the connection.
With `execute()`, an interrupted wait closes the connection even before the first result arrives.

### Opening a pipeline

Call [`tr->pipeline()`](Pipeline.md) to queue commands without waiting between submissions.

```c++
[[nodiscard]] auto pipeline() -> std::shared_ptr< pq::pipeline >;
```

The pipeline keeps the transaction alive and takes [command access](Pipeline.md#pipeline-ownership) until it finishes. Entering pipeline mode does not wait for a server response.
Inside an [explicit transaction](Pipeline.md#using-an-explicit-transaction), finish the pipeline before committing or rolling back. Synchronization leaves the transaction open.
Pending results, active pipeline mode or a preceding streamed query without an intervening ordinary command raise `std::logic_error`.
A closed connection or failed libpq mode change raises `tao::pq::connection_error`. Failure to enter leaves the previous owner in place.

<a id="nonblocking-result-retrieval"></a>

### Nonblocking reads

```c++
[[nodiscard]] auto try_get_result() -> std::optional< result >;
```

After `send()`, use `try_get_result()` on the same transaction or pipeline to process input already buffered by libpq.
This works for SQL text and prepared statements. The method never waits for socket readiness, calls the polling callback or uses the configured timeout.
The [event loop](Event-Loop.md#event-loop) drives outgoing data with `try_flush()` and reads available input with `consume_input()`.

| Outcome | Meaning |
|---|---|
| A result | One complete result, streamed chunk, skipped pipeline command or sync marker is available. The returned result owns its data. |
| `std::nullopt` | More input is needed. Keep the owner alive and resume later without resending the command. |
| SQL exception | PostgreSQL reported an error. For a complete response the exception carries the same SQLSTATE and diagnostics as `get_result()`. |

**An empty result and an incomplete response are different.** A query returning zero rows still produces an engaged optional.
The [read errors](#waiting-for-a-result) also apply here. Recursive nonblocking retrieval throws `std::logic_error` without consuming the next result.
In a pipeline, [track outstanding commands and markers](Pipeline.md#nonblocking-retrieval) before attempting another read.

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
      wait_for_socket(
         { connection->socket(), true, write }, deadline );
      connection->consume_input();
   }
}

const auto answer = response->as< int >();
```

Assigning `std::nullopt` clears an engaged optional. Before clearing or replacing the result, finish using its views or [keep a copy of the result](Result.md#copying-moving-and-assigning-results).

An ordinary command result is provisional until the end of its response. For example, a deferred constraint can fail after PostgreSQL reports the affected row count.
taoPQ retains the native result between calls and reports a late error in place of success. Keep the transaction alive even if [`is_busy()`](Session.md#checking-status) returned false.
Outside pipeline mode, the response remains pending until taoPQ delivers the result or reports its error.
Even if libpq has already parsed `ReadyForQuery`, a new `send()`, `execute()`, `execute_start()` or `stream_start()`, prepared statement management and entering pipeline mode throw `std::logic_error`.
Starting a child transaction or COPY, committing and accessing a large object in a database transaction throw `std::logic_error`.
These checks preserve the pending response. Continue reading it through the same transaction, or roll back the enclosing database transaction or savepoint.
A [direct transaction](#direct-transactions) must finish reading before either explicit finish operation.

You can switch to `get_result()` at any point to finish reading with the usual timeout. After an interrupted blocking wait, you can resume with `try_get_result()` if the connection is still open and the result has yet to be consumed.
A failed drain closes the connection.

For [streaming](#streaming-query-results), select chunk mode immediately after submission. Process each `tuples_chunk` and [read through the final result](#recognizing-completion).
For [pipelines](Pipeline.md#recognizing-command-completion), use `try_get_result()` for both commands and `pipeline_sync` markers. After a statement error, [drain all outstanding groups](Pipeline.md#draining-a-pipeline), including `pipeline_aborted` results and markers.
If an implicit commit fails at synchronization, the marker remains pending. Call `try_get_result()` again.

**COPY requires its own [transfer API](Bulk-Transfer.md).** Encountering a COPY response in `try_get_result()` closes the connection and throws `tao::pq::error`.
On the blocking path, `get_result()` and `execute()` abort unexpected COPY input or request cancellation of COPY output. After recovering from unexpected COPY output they throw `tao::pq::error`.

### Streaming Query Results

For a large sequential query, start with chunk mode. [Compare retrieval options](Performance.md#retrieval) if you need batches on demand or bulk transfer.

[Recognize completion](#recognizing-completion) · [Stop early](#stopping-a-stream-early) · [Recover after a failure](#recovering-after-a-processing-failure) · [Reuse the connection](#reusing-a-connection-after-streaming)

In an event loop, use [`stream_start()`](Event-Loop.md#streaming-a-query) for automatic chunk mode selection and socket I/O.
For manual retrieval outside pipeline mode, call `set_chunk_mode()` immediately after `send()` and before reading input.
In a pipeline, [select chunk mode for each query in turn](Pipeline.md#selecting-chunk-mode). Read skipped commands without calling `set_chunk_mode()`.

```c++
void set_chunk_mode( const stream_options options );
```

`set_chunk_mode()` takes the same `stream_options` as [`stream_start()`](Event-Loop.md#streaming-a-query).
Use `.rows_per_chunk = 1` to receive one row at a time or a larger value to receive up to that many rows per result.
[Choose a chunk size](Performance.md#choosing-a-chunk-size) based on row width and your [memory budget](Performance.md#memory-consumption).

An omitted or nonpositive `rows_per_chunk` throws `std::invalid_argument`. `set_chunk_mode()` throws `std::logic_error` if there is no pending query or a synchronization marker is next.
These checks run before the native mode call and its logging callbacks. You can correct the size and retry without resending the query.
A closed connection raises `tao::pq::connection_error`. If libpq rejects a mode change, taoPQ throws `tao::pq::error` and leaves the query pending. Continue reading without resending it.

#### Recognizing completion

> [!IMPORTANT]
> **A streamed query can fail after delivering rows.** Keep reading after every `tuples_chunk`, even a short one. In autocommit mode, `INSERT ... RETURNING` can deliver all its rows before a [deferred constraint fails](#statement-outcomes).

A statement that returns a row set ends successfully with an empty `tuples_ok` result, even if the row set was empty.
A command without a row set, such as `DELETE` without `RETURNING`, returns `command_ok` on success.

For example, a successful six-row query with a chunk size of four produces three [results](Result.md#result-status).

| Result | Status | Rows | Next step |
|---|---|---:|---|
| First | `tuples_chunk` | 4 | Process the rows and keep reading. |
| Second | `tuples_chunk` | 2 | Keep reading even though the chunk is short. |
| Third | `tuples_ok` | 0 | The statement succeeded. |

With [`try_get_result()`](#nonblocking-result-retrieval), `std::nullopt` means the next result is still pending.
Inside a database transaction, [commit](#committing-a-transaction) can still fail after statement success.

The [runnable example](../example/streaming/main.cpp) sums 100,000 integers in chunks of up to 256 rows.
It keeps only the current chunk and prints `100000 rows, sum = 5000050000` after the final result confirms success.

This example reads one name per chunk and assumes `users.name` is non-null.
If names can be NULL, use `result.as<std::optional<std::string>>()` for each row.

```c++
auto tr = connection->direct();
tr->send( "SELECT name FROM users ORDER BY name" );
tr->set_chunk_mode( { .rows_per_chunk = 1 } );

while( true ) {
   const auto result = tr->get_result();
   if( result.empty() ) {
      break;
   }
   std::cout << result.as< std::string >() << '\n';
}
```

See [PostgreSQL's guide to retrieving results in chunks➚](https://www.postgresql.org/docs/17/libpq-single-row-mode.html).

#### Stopping a stream early

If you break out of the loop early, the response remains pending. PostgreSQL may still be executing the statement.
For [`query_stream`](Event-Loop.md#streaming-a-query), drain with `poll_next()`, optionally requesting cancellation through `stream.make_cancel_handle()`. Rollback is unavailable until the stream finishes. Abandoning it closes the connection.

The following choices apply to manual chunked queries outside pipeline mode. [Pipelines](Pipeline.md#consuming-synchronization-markers) and [COPY](Bulk-Transfer.md#transfer-lifecycle) have their own completion rules.

| What you need | What to do |
|---|---|
| Every row | [Read through the final result](#recognizing-completion). |
| At most a known number of rows | Use SQL [`LIMIT`➚](https://www.postgresql.org/docs/current/queries-limit.html) when writing the query. |
| Batches on demand | Choose a [cursor](#postgresql-cursors) before starting. |
| A temporary pause | [Resume when the consumer has capacity](Event-Loop.md#consumer-backpressure). |
| No more rows, but the same connection | [Drain the response](#draining-outstanding-results). |
| Stop expensive server work | Request [cancellation](Cancellation.md#nonblocking-cancellation-dispatch) and finish reading the response. |
| Abandon a database transaction or savepoint | [Roll back](#aborting-a-transaction). |
| Stop immediately and give up the session | Remove socket watches and [close the connection](Connection.md#closing-a-connection) for all owners. |

To cancel a stream submitted with `send()`, create a handle with `connection->make_cancel_handle()` on the owning thread between reads.
Dispatch with `cancel()` or `cancel_start()`. Keep reading and discard unwanted chunks. The statement can still succeed if cancellation arrives too late.
Finish dispatch and resolve the statement outcome before issuing another command, including rollback. Follow the [cancellation recovery rules](Cancellation.md#recovering-the-connection) if delivery is uncertain.

#### Draining outstanding results

For manual retrieval, keep the same transaction alive. For a streamed `SELECT` with an outstanding response on `tr`, discard the remaining results without converting their rows.

```c++
while( tr->has_pending_result() ) {
   (void)tr->get_result();
}
```

Draining lets the query run to completion. It can block and a late SQL error can still propagate.
In an event loop, use [`try_get_result()` with manual I/O](Event-Loop.md#driving-a-query) and keep the cleanup deadline active.
Use the final result or terminal error to recognize completion. Neither the row count nor [connection status](Error-Handling.md#what-connection-status-tells-you) establishes it.

| With unread results after `send()` | [Direct transaction](#direct-transactions) | Database transaction or savepoint |
|---|---|---|
| Continue reading, drain or request cancellation | Supported | Supported |
| Commit | Rejected | Rejected |
| Explicit rollback | Rejected | Drains outstanding results before rollback |
| Release the last owner | Closes the connection, even if only the final result remains | [Cleanup depends on how the handle was created](#transaction-destruction) |

Direct transactions use autocommit. Their `rollback()` cannot undo committed changes.
For a database transaction or savepoint, [rollback](#draining-and-failure) can wait for the statement because it drains without cancelling it.
In an event loop, drive [`rollback_start()`](#nonblocking-control) to completion. Once rollback starts, advance only the finish attempt.

#### Recovering after a processing failure

| Failure | Recovery |
|---|---|
| C++ conversion | Inspect the retained result, skip the value or try another conversion. Continue reading or [stop early](#stopping-a-stream-early). |
| Application processing | Drain, roll back when permitted or close the connection. Preserve the original failure if cleanup also fails. |
| PostgreSQL statement error | [Check the connection](Error-Handling.md#can-i-reuse-the-connection) and [roll back a failed transaction or savepoint](Error-Handling.md#recovering-a-transaction-or-savepoint). |
| `query_canceled` from cancellation or a server timeout | Finish any cancellation dispatch and [recover the transaction](Cancellation.md#recovering-the-connection) if needed. |
| [Transport failure](Error-Handling.md#transport-failures) | Replace a failed connection and [check the outcome before retrying](Error-Handling.md#retry-decisions). |

Conversion and application errors leave subsequent results unread.
For built-in conversion failures, [`e.diagnostics.row`](Result-Type-Conversion.md#after-a-conversion-failure) counts from zero within the current result. Add the number of rows in earlier chunks for a stream-wide index.

> [!WARNING]
> Rollback cannot undo external effects. For example, a late error can leave a partially written export. If readers require a complete file, write to a temporary file and publish it only after statement success and any required commit.

#### Reusing a connection after streaming

After a stream outside pipeline mode, libpq can retain the streaming mode even after the response ends.
Resolve any [transaction error](Error-Handling.md#recovering-a-transaction-or-savepoint) before proceeding.

| Next operation | Requirement |
|---|---|
| Ordinary statement | Finish the previous response. |
| Another stream | Submit the next statement and select chunk mode again. |
| [Enter pipeline mode](Pipeline.md#opening-a-pipeline-after-streaming) | Complete an intervening ordinary query, even if the stream ended in error. |
| [Pool return](Connection-Pool.md#reuse-checks) with `preserve` | The pool discards a connection that still has streaming mode set. An ordinary query you already need can clear it. |
| Pool return with [`discard_all`](Connection-Pool.md#resetting-sessions-on-checkout) | The scheduled reset can clear the mode on an otherwise reusable connection. |
| Release a direct transaction with unread results | Releasing its last owner closes the connection. The pool discards it on return. |

### PostgreSQL cursors

Use [chunked results](#streaming-query-results) for a sequential scan. One query produces all the chunks.
Choose a PostgreSQL cursor when you want to run other statements on the same connection between batches,
change the batch size as you go, or stop early without reading the remaining rows.
Each `FETCH` is a separate SQL command and adds a round trip when executed synchronously.

The example lists active users after a previously processed ID, `last_id`.
Open a database transaction with `transaction()`. The default cursor lasts only for that transaction,
so `direct()` cannot keep it open between statements. Use `NO SCROLL` for forward-only reading.

```c++
auto tr = connection->transaction();
tr->execute(
   "DECLARE active_users NO SCROLL CURSOR FOR "
   "SELECT id, name FROM users "
   "WHERE active AND id > $1 ORDER BY id",
   last_id );

while( true ) {
   const auto batch = tr->execute(
      "FETCH FORWARD 100 FROM active_users" );
   if( batch.empty() ) {
      break;
   }

   for( const auto [ id, name ] :
        batch.iter< std::tuple< int, std::string > >() ) {
      process_user( id, name );
   }
   // Run other statements on tr before the next FETCH.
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

**Nonblocking execution.** Use [nonblocking transaction control](#nonblocking-control) for transaction boundaries.
Submit each cursor command with `tr->send()` and drive [`try_get_result()`](#nonblocking-reads)
to completion before sending the next command, including after `DECLARE` and `CLOSE`.
For a forward fetch with a positive count, `std::nullopt` means the response is pending.
An engaged result with zero rows means you have reached the end.

<a id="nonblocking-transaction-control"></a>

## Nonblocking control

Use these operations to manage a transaction from an [event loop](Event-Loop.md#event-loop). Both move-only attempt types are available through `<tao/pq.hpp>`.

[Drive an attempt](#driving-an-attempt) · [Handle failures](#ownership-and-recovery) · [Report a commit](#reporting-a-nonblocking-commit) · [Schedule retries](#application-managed-retries)

The [`retry_transaction()` helper](#retrying-transactions) is synchronous even if its callable uses `execute_start()`.
For nonblocking control, the application drives every operation and decides whether to start another transaction.

| Responsibility | Synchronous retry helper | Event loop |
|---|---|---|
| Start, commit and roll back | Helper | Application |
| Execute the work and ensure replay safety | Application callable | Application |
| Classify failures and schedule retries | Helper, with optional `on_retry` | Application |
| Enforce deadlines | Helper checks its budget around application work | Application checks time and schedules timers |
| Keep the same session if needed | Choose the [connection overload](Connection-Pool.md#retrying-a-transaction) | Retain the checkout |

### Transaction lifecycle

The [event-loop example](../example/event_loop/main.cpp) runs one top-level transaction. A successful query produces a provisional result. Only a confirmed commit makes it final.

```text
transaction_start()
    ↓
Poll until the transaction is available
    ↓
Execute and consume the work
    ├── Failure → Roll back if possible, then classify the failure
    └── Success → commit_start()
                      ↓
                  Poll to completion
                      ↓
                  Classify the commit outcome
```

Every start method can throw immediately. Handle errors from both submission and polling.
Keep each pending attempt until it completes or you deliberately [abandon it](#abandoning-an-attempt). A submitted [commit needs special handling](#reporting-a-nonblocking-commit).

| Start an operation | Pending `poll()` | Successful `poll()` |
|---|---|---|
| `connection->transaction_start(...)` | Null pointer | Shared pointer to the new transaction |
| `tr->subtransaction_start()` | Null pointer | Shared pointer to the new child |
| `tr->commit_start()` | `false` | `true` after commit or savepoint release |
| `tr->rollback_start()` | `false` | `true` after rollback and any required release |

Use the returned handle for subsequent work. Keep the parent alive and resume it only after the child finishes successfully.
Finishing a [direct handle](#direct-transactions) releases it locally without committing or undoing earlier statements.

<details class="custom-block details">
<summary><code>connection-&gt;transaction_start(options) → transaction_attempt</code></summary>

```c++
[[nodiscard]] auto transaction_start( transaction_options options = {} )
   -> transaction_attempt;
```

</details>

On the current transaction, use these methods to start a child or finish the transaction.

```c++
[[nodiscard]] auto subtransaction_start() -> transaction_attempt;
[[nodiscard]] auto commit_start() -> transaction_finish_attempt;
[[nodiscard]] auto rollback_start() -> transaction_finish_attempt;
```

The connection method `transaction_start()` accepts the same [`transaction_options`](Connection.md#creating-a-database-transaction) as `transaction()`.
A child of a direct transaction starts a database transaction. A child of a database transaction creates a savepoint.

### Driving an attempt

```c++
// transaction_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() & -> std::shared_ptr< transaction >;

// transaction_finish_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() & -> bool;
```

Call `poll()` immediately. A null transaction pointer or `false` means the operation needs more I/O.
Follow the [common polling protocol](Event-Loop.md#polling-an-attempt). Use `interest()` to watch for reading and, when requested, writing. Poll again on either event and update the registration after each incomplete poll.
Use [level-triggered readiness or recheck current readiness](Event-Loop.md#readiness-and-event-triggering) when rearming.
Unlike connection establishment and cancellation, a transaction attempt can need both directions at once.

The [event-loop example](../example/event_loop/main.cpp) uses the [same wait helper](../example/attempt.hpp) for transaction startup and [query execution](Event-Loop.md#running-one-statement).
Its [transaction helpers](../example/event_loop/transaction.hpp) preserve the commit outcome and handle rollback on failure.

<!-- source: example/event_loop/main.cpp -->
```c++
auto run_query( tao::pq::connection& c, const pg_usec_time_t deadline ) -> int
{
   check_deadline( deadline );
   const auto tr = complete( c.transaction_start(), deadline );

   try {
      check_deadline( deadline );
      auto query = tr->execute_start( "SELECT $1::integer + $2", 19, 23 );
      const auto answer = complete( query, deadline ).as< int >();
      commit( *tr, deadline );
      return answer;
   }
   catch( ... ) {
      rollback_after_error( *tr, deadline );
      throw;
   }
}
```

A transaction attempt sends the command as soon as possible. It flushes output, consumes input and processes buffered results internally.
It never waits for socket readiness, uses the connection timeout or invokes the polling callback. Logging, notice and notification callbacks still run synchronously.
The event loop owns the deadline. Remove registrations before releasing the attempt or closing the connection.

### Ownership and recovery

An attempt retains the transaction, its parents and the connection, including any pool checkout.
Until it finishes, the attempt has exclusive use of the connection protocol. Other commands, result reads, pipeline changes, explicit notification processing, `try_flush()`, `is_busy()` and `consume_input()` throw `std::logic_error`.
You can inspect status, change handlers or timeouts, use an existing cancellation handle or call `close()` outside callbacks. Native libpq access bypasses these checks.
If `interest()` cannot obtain a socket, it throws `tao::pq::connection_error`. It does not complete the attempt. Use `poll()` to learn the outcome.
A moved-from or completed attempt rejects `poll()` and `interest()` with `std::logic_error`.
Recursive polling from a callback also throws `std::logic_error` and leaves the outer operation in progress.

#### Moving an attempt

Both attempt types are move-only. Move construction and move assignment are `noexcept`.
[Move the handle only between calls](Event-Loop.md#attempt-lifetime). Callbacks must keep it alive and in place, including during commit logging.

**Assigning over a pending attempt [abandons it](#abandoning-an-attempt) and closes its connection.**

<details class="custom-block details">
<summary>Copy, move and destruction of both attempt types</summary>

```c++
transaction_attempt( const transaction_attempt& ) = delete;
transaction_attempt( transaction_attempt&& ) noexcept;
auto operator=( const transaction_attempt& )
   -> transaction_attempt& = delete;
auto operator=( transaction_attempt&& ) noexcept
   -> transaction_attempt&;
~transaction_attempt();
```

```c++
transaction_finish_attempt(
   const transaction_finish_attempt& ) = delete;
transaction_finish_attempt(
   transaction_finish_attempt&& ) noexcept;
auto operator=( const transaction_finish_attempt& )
   -> transaction_finish_attempt& = delete;
auto operator=( transaction_finish_attempt&& ) noexcept
   -> transaction_finish_attempt&;
~transaction_finish_attempt();
```

</details>

#### Submission and completion

**Check the [submission deadline](Event-Loop.md#notifications-and-deadlines) before calling a start method.** It can send SQL before the first `poll()`.
The usual [start](#start-failures) and [finish](#terminating-a-transaction) checks apply.
Order errors, pending results on commit and local allocation failures leave the original owner in place. The [retry helper](#finishing-the-work) alone can finish its managed transaction.

An accepted finish attempt consumes the transaction on success or failure. When finishing a child successfully, taoPQ reads the entire response before restoring the parent.
A direct transaction with no pending results finishes locally on the first poll.

**Rollback.** Finish any [`query_stream`](Event-Loop.md#streaming-a-query) first. Only advance the finish attempt once rollback starts. It discards provisional results and drains pending responses without cancelling the query.
One `poll()` can drain many buffered results. To give other callbacks a turn, consider [processing results in batches](Event-Loop.md#buffered-data-and-fairness) before `rollback_start()`.
For a savepoint, the attempt sends `RELEASE` only after `ROLLBACK TO` succeeds.

**Start, rollback and savepoint failures.** A failure after submission closes the connection and propagates the original exception, including SQL errors, `tao::pq::connection_error` for lost transport or `tao::pq::error` for an unexpected command response.
A failed drain also closes the connection, including when it encounters active COPY.

#### Reporting a nonblocking commit

Handle exceptions from both `commit_start()` and `poll()`. On a closed connection, a top-level commit raises `tao::pq::connection_error` before submission.
Once submission begins, the [top-level commit outcomes](#top-level-commit-outcomes) apply. If sending `COMMIT` fails, `commit_start()` itself can throw `tao::pq::transaction_outcome_unknown` before returning an attempt.

```text
Check deadline
    ↓
commit_start() ── Exception → Classify the outcome
    ↓
poll()
    ├── true      → Confirmed commit
    ├── Exception → Classify the outcome
    └── false     → Wait for readiness or expiry
```

On readiness, poll the same attempt again. An empty output buffer does not confirm commit.
**At the hard deadline, remove socket registrations, close the connection and poll the pending attempt once more.**
The final poll reports any outcome already recorded, even if cleanup failed. Without confirmation it throws `tao::pq::transaction_outcome_unknown` with a nested cause.
[Abandoning the attempt](#abandoning-an-attempt) cannot report the outcome. See [handling an in-flight commit](Event-Loop.md#handling-an-in-flight-commit) for the example's wait loop.

The [event-loop helpers](../example/event_loop/transaction.hpp) share one deadline from connection setup through completion. They attempt rollback only while time remains and preserve the original error if cleanup fails.
The example reports uncertain commits separately and never retries. For [application-managed retries](#application-managed-retries), track rollback success separately. Seeing the original exception again does not establish that cleanup succeeded.

#### Abandoning an attempt

Destroying or overwriting an unfinished attempt between calls abandons it immediately.
Abandonment closes the connection without waiting for a response, cancelling the query or issuing rollback.
An abandoned top-level commit logs `commit_outcome_unknown` before confirmation or `commit_cleanup_failed` after confirmation. Destruction cannot return an outcome.
After a successful nonblocking start, **abandoning the transaction closes the connection**. To keep the session, explicitly finish the transaction before releasing it.
See [mixing synchronous and nonblocking operations](#mixing-synchronous-and-nonblocking-operations).
Keep a parent alive while finishing its child. If finishing the child releases the last owner of a database transaction, taoPQ closes the connection to avoid blocking in the parent's destructor.

### Application-managed retries

Use a bounded number of attempts and one [absolute deadline](Timeouts.md#deadlines-in-an-event-loop) across checkout, work, cleanup and backoff.
Only retry [work that is safe to repeat](#replay-safety). Start a **new top-level transaction** each time and repeat the reads and decisions that determine the writes.

The event loop can drive each attempt through callbacks or a [taoPQ task](Event-Loop.md#composing-attempts-with-coroutines).
Let the loop [schedule backoff](#deadlines-and-backoff) between attempts. [`yield()`](Event-Loop.md#yielding-to-the-event-loop) does not wait for a timer.

```pseudocode
while attempts and time remain:
    acquire or reuse a suitable connection
    start a new transaction
    run the complete operation and consume its results

    if work failed:
        save the original failure
        finish outstanding operations and roll back if possible
        stop unless rollback succeeded
    else:
        if out of time: apply the expiry policy and stop
        submit commit and determine its outcome
        if committed: return the result
        if outcome unknown: stop and reconcile

    discard provisional results
    stop unless replay is safe and the failure warrants it
    stop if out of attempts or time
    release the checkout unless the session is required
    schedule backoff and resume when the timer fires
```

Handle checkout and transaction start failures separately. If a [local check prevents commit submission](#before-submission), resolve the problem or roll back the still-active transaction.
In a coroutine, [await rollback outside the exception handler](Event-Loop.md#exceptions-and-recovery).
Before rollback, [finish any active operation](Event-Loop.md#driving-a-query). Drive `rollback_start()` through completion on a usable connection.

#### Deciding whether to replay

This is a conservative application policy. The [automatic eligibility rules](#failure-and-replay-rules) apply only to the synchronous helper. Any broader policy requires an explicit [application decision](Error-Handling.md#retry-decisions).

| Failure or outcome | Recommended action |
|---|---|
| Serialization failure (`40001`) or deadlock (`40P01`) during transaction work | Consider replay after successful rollback. |
| PostgreSQL rejects `COMMIT` with either error | The transaction has ended. Consider replay without another rollback. |
| Confirmed commit, even if cleanup failed | Return success. Replace a closed connection before further work. |
| `commit_rolled_back` | Identify the original error before deciding whether to replay. |
| `transaction_outcome_unknown` | [Reconcile the write](Error-Handling.md#reconciling-an-uncertain-write) before replay. |
| Lost connection during work or failure after rollback submission | Stop the retry sequence and discard the unusable connection. |
| Cancellation or deadline expiry | Stop scheduling attempts. Preserve any submitted commit outcome. |
| Checkout or transaction start failure | Handle acquisition or [start failure](#start-failures) separately. |
| Other SQL or application errors | Apply the recovery policy for that error. |

#### Restarting after savepoint recovery

Keep the original failure while [rolling back the child](#nonblocking-savepoint-recovery). Successful recovery restores the parent. It does not start a new transaction or refresh a transaction-wide snapshot.

```text
child->rollback_start() → Poll until rollback succeeds
    ├── Expected local conflict → Continue through the parent
    └── Whole transaction must be retried
            ↓
        parent->rollback_start() → Poll until rollback succeeds
            ↓
        Schedule a new transaction if eligible
```

Stop if either rollback fails. This sequence assumes the parent is the top-level transaction. For nested savepoints, finish each enclosing child in order.
Unlike the [synchronous retry helper](#savepoints-and-automatic-retries), your application can use the saved failure to choose a full restart even after the parent becomes healthy.
Abandoning a nonblockingly created savepoint closes the connection and prevents further work on the parent.

#### Deadlines and backoff

Check time before each submission, including `commit_start()`. **Once submission of a top-level commit begins, expiry cannot tell you whether it committed.**

| When time runs out | Action |
|---|---|
| Before starting work or during backoff | Stop without starting another operation. |
| During work | Stop ordinary work. Follow your [cancellation and cleanup policy](Event-Loop.md#execution-and-cleanup-deadlines). |
| Before submitting commit | Skip commit. Roll back only if cleanup time remains. |
| Pending commit at the hard deadline | Remove registrations, close the connection and [poll the same attempt once more](#reporting-a-nonblocking-commit). Act on its reported outcome. |

Remove obsolete socket registrations and timers before advancing to another attempt. Use an event-loop timer for backoff. Sleeping on the event-loop thread delays unrelated operations.
Check the attempt limit and deadline again before restarting.

For pooled work, use [nonblocking checkout](Connection-Pool.md#nonblocking-checkout) on the event-loop thread. Release the checkout before backoff unless you [need the same session](Connection-Pool.md#session-state-across-attempts).
A later checkout can fail or provide a different session. Reestablish any prerequisites before repeating the work.

## Manual Transaction Handling

Prefer the transaction methods above. Manual SQL bypasses taoPQ's owner tracking. A manual `COMMIT` can leave a live C++ handle with no database transaction.
Reserve the `TAOPQ_` prefix for taoPQ's own savepoints. A manual savepoint with the same name can hide a managed one.

If you manage the session yourself, use `execute()` on the same connection for [`BEGIN`](https://www.postgresql.org/docs/current/sql-begin.html), [`COMMIT`](https://www.postgresql.org/docs/current/sql-commit.html) and [`ROLLBACK`](https://www.postgresql.org/docs/current/sql-rollback.html).
For nested work, use [`SAVEPOINT`](https://www.postgresql.org/docs/current/sql-savepoint.html), [`RELEASE SAVEPOINT`](https://www.postgresql.org/docs/current/sql-release-savepoint.html) and [`ROLLBACK TO SAVEPOINT`](https://www.postgresql.org/docs/current/sql-rollback-to.html).

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
