# Timeouts and deadlines

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

[Choose a limit](#choosing-a-timeout) · [Limit a statement](#limiting-a-statement) · [Combine limits](#combining-server-and-client-timeouts) · [Limit a request](#one-deadline-for-a-request) · [Use an event loop](#deadlines-in-an-event-loop) · [Recover after expiry](#errors-and-recovery) · [Configure a pool](#connection-pools)

## Choosing a timeout

Choose who should act when time runs out. You can combine limits when you need both a bound on server work and a way to stop waiting for a response.

| Enforced by | Mechanism | What it controls |
|---|---|---|
| [PostgreSQL](#postgresql-limits) | `statement_timeout`, `lock_timeout` | How long the server lets a statement run or wait for a lock |
| [taoPQ](#client-side-waits) | `set_timeout()`, `set_deadline()` | Socket waits and submission deadlines for synchronous operations |
| [Your application](#deadlines-in-an-event-loop) | Event-loop timers and deadline checks | When to stop submitting work, request cancellation or abandon a pending operation |

### Synchronous and nonblocking operations

| Setting | `execute()` | `execute_start()` and `query.poll()` |
|---|---|---|
| `connection->set_timeout()` | Limits socket waits for this operation | Ignored |
| `connection->set_deadline()` | Shares an absolute limit across operations | Ignored |
| [Polling callback](Callbacks.md#customizable-poll-callback) | Called when waiting for readiness | Ignored |
| PostgreSQL statement and lock timeouts | Apply on the server | Apply on the server |
| Application deadline | Can be passed to taoPQ with `set_deadline()` | Enforce it in the event loop |

The five-second timeout below applies only to subsequent synchronous operations.

```c++
connection->set_timeout( std::chrono::seconds( 5 ) );
auto query = connection->execute_start( statement );
```

For this query, [poll immediately](Event-Loop.md#polling-an-attempt) and arrange your own timer.

## Limiting a statement

For a synchronous query, give taoPQ a longer socket wait than PostgreSQL's `statement_timeout`.
This gives the server time to report the cancellation and the client time to read it. If the socket wait times out first, taoPQ closes the connection.

On an idle connection with no existing timeout or deadline, this sets a transaction-local server limit and a five-second client wait. Reset the client setting on both success and failure.

```c++
using namespace std::chrono_literals;

connection->set_timeout( 5s );
try {
   const auto tr = connection->transaction();
   tr->execute(
      "SELECT set_config('statement_timeout', $1, true)",
      "2s" );
   tr->execute( "SELECT 1" );
   tr->commit();
}
catch( ... ) {
   connection->reset_timeout();
   throw;
}
connection->reset_timeout();
```

Resetting the timeout only restores the client setting. If a call throws, [check whether the connection is reusable](#errors-and-recovery) before sending more work.

## Client-side waits

### Connection and checkout limits

| Mechanism | What it limits | What happens on expiry |
|---|---|---|
| libpq `connect_timeout` | Synchronous establishment without a taoPQ deadline, per host or address | libpq can try the next address or host |
| `connection::create(info, deadline)` or `pool->connection(deadline)` | Establishment or checkout and subsequent synchronous work | Acquisition throws `timeout_reached` on expiry |
| [`pool->add_connection(deadline)`](Connection-Pool.md#adding-an-idle-connection) | Establishment, initialization and validation of one idle session | Throws `timeout_reached` and leaves the session out of the pool |
| `connection::set_timeout()` | Socket waits within one synchronous operation | A final polling timeout closes the connection |
| `connection::set_deadline()` | Synchronous operations on one connection until changed or cleared | Reject a new submission or close the connection if another wait is needed |
| [`transaction_retry_options::deadline`](Transaction.md#one-deadline-across-attempts) | All attempts, including checkout, rollback and backoff | Stop retries and preserve confirmed commit outcomes |
| `connection_pool::set_timeout()` | Default operation timeout on borrowed connections | Same behavior as the connection setting |

libpq measures [`connect_timeout`➚](https://www.postgresql.org/docs/17/libpq-connect.html) in seconds. With multiple hosts or addresses the total wait can exceed that value.
[`create(info, deadline)`](Connection.md#connection-establishment-with-a-deadline) uses one absolute limit across all addresses and ignores `connect_timeout`.
For [nonblocking establishment](Connection.md#nonblocking-connection-establishment), enforce the deadline yourself.

### Relative timeouts and absolute deadlines

By default, taoPQ waits indefinitely for socket readiness. [`set_timeout()`](Connection.md#timeouts) accepts a duration convertible to milliseconds.
Both the relative timeout and the absolute deadline persist across operations. Each synchronous operation snapshots them at the start.
The relative timeout runs from the start of the operation. An earlier [absolute deadline](Connection.md#sharing-a-deadline) shortens the wait.
`execute()` takes its timeout before submission. With separate `send()` and `get_result()` calls, each `get_result()` starts a fresh timeout, even for successive chunks.
In a pipeline, each `consume_sync()` also starts a fresh timeout. [Share an absolute deadline](#one-deadline-for-a-request) to limit waits across the batch.

**A zero timeout still uses the synchronous API.** Zero or a negative duration requests an immediate readiness check at each wait.
Ready sockets can still make progress after the relative timeout elapses. A final polling timeout closes the connection.
Use `reset_timeout()` to remove the relative limit and `reset_deadline()` to clear the absolute limit.

## PostgreSQL limits

| Mechanism | What it limits | What happens on expiry |
|---|---|---|
| `statement_timeout` | One statement, including lock waits | PostgreSQL cancels the statement |
| `lock_timeout` | Each individual lock acquisition attempt | PostgreSQL cancels the statement |
| `idle_in_transaction_session_timeout` | Time waiting for the client inside an open transaction | PostgreSQL terminates the session |
| `idle_session_timeout` | Time waiting for the client outside a transaction | PostgreSQL terminates the session |
| `transaction_timeout` | Total transaction duration, including a single implicit transaction | PostgreSQL terminates the session |

A zero value disables the corresponding PostgreSQL timeout.

Check the [server settings➚](https://www.postgresql.org/docs/17/runtime-config-client.html) available on your PostgreSQL version.
For example, `transaction_timeout` requires PostgreSQL 17 or newer. The [libpq version requirement](Requirements.md#database-requirements) applies to the client.

## Combining server and client timeouts

Use an explicit database transaction to limit server settings to the work that follows.
[`SET LOCAL`➚](https://www.postgresql.org/docs/17/sql-set.html) requires a fixed value in the SQL.
To bind a timeout, use [`set_config()`➚](https://www.postgresql.org/docs/17/functions-admin.html#FUNCTIONS-ADMIN-SET) with `true` for transaction-local scope.
Keep the setting name in the SQL and bind the duration as a string with explicit units.

Assume `accounts.id` is unique and `balance` is non-null. Set both limits in one round trip and check that exactly one account changed before committing.
A short lock timeout limits the wait for a conflicting lock. A longer statement limit also covers execution after the lock is acquired.
The client allows extra time to receive PostgreSQL's response.

```c++
using namespace std::chrono_literals;

connection->set_timeout( 5s );
{
   const auto tr = connection->transaction();
   tr->execute(
      "SELECT set_config('lock_timeout', $1, true), "
      "set_config('statement_timeout', $2, true)",
      "250ms", "2s" );

   tr->execute(
      "UPDATE accounts SET balance = balance + $1 "
      "WHERE id = $2",
      amount, id )
      .expect_rows_affected( 1 );
   tr->commit();
}
```

The server settings revert on commit or rollback. The five-second client setting remains in effect.
Keep the transaction in a scope where an exception releases its last owner, or [roll back explicitly](Transaction.md#aborting-a-transaction) if you catch the error while holding it.

* PostgreSQL applies `lock_timeout` separately to each lock request. Several waits can add up. If both limits are enabled, keep `lock_timeout` shorter than `statement_timeout` so it can fire first.
* PostgreSQL starts measuring the statement when it receives the relevant protocol messages. Each statement gets its own limit.

If the statement timeout is a `std::chrono::milliseconds` value, use the following call in place of the first `tr->execute()` above.

```c++
using namespace std::chrono_literals;

const auto timeout = 2000ms;
tr->execute(
   "SELECT set_config('lock_timeout', $1, true), "
   "set_config('statement_timeout', $2, true)",
   "250ms", std::to_string( timeout.count() ) + "ms" );
```

A direct transaction uses autocommit. A transaction-local setting made in a separate autocommit statement cannot govern the next statement.
Rolling back to a savepoint also undoes settings made after that savepoint. Releasing it leaves them in effect until the enclosing transaction ends.

### Combining limits in an event loop

For a single statement, you might choose the following limits. Use only the ones your application needs.

| Limit | Value | Purpose |
|---|---|---|
| PostgreSQL `lock_timeout` | 500 ms | Limit each lock wait |
| PostgreSQL `statement_timeout` | 2 s | Bound statement execution, including lock waits |
| Execution deadline | 3 s after submission starts | Allow time for submission and response delivery |
| Cleanup deadline | 5 s after submission starts | Reserve the last two seconds for cancellation and recovery |

The application starts its clock before PostgreSQL receives the statement. A lock wait can start later still.
Network latency, server scheduling and response size affect which limit you observe first. Even with a shorter server limit, the client can run out of time before it receives the error.

## One deadline for a request

A five-second limit on each statement can allow a sequence of statements to run for much longer than five seconds.
For [synchronous checkout with a deadline](Connection-Pool.md#choosing-a-checkout-method), pass a `steady_clock` time point. Here checkout and the transaction share five seconds. Each subsequent transaction operation also has a two-second socket wait limit.

Assume `accounts.id` is unique and `balance` is non-null. Check both row counts inside the transaction. If either account is missing, the check throws before commit.
This example omits application rules for validating the amount and balances. Use the [transaction outcome rules](Error-Handling.md#transaction-outcomes) if commit fails.

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
const auto c = pool->connection( deadline );
c->set_timeout( 2s );
{
   const auto tr = c->transaction();

   tr->execute(
      "UPDATE accounts SET balance = balance - $1 "
      "WHERE id = $2",
      amount, from_id )
      .expect_rows_affected( 1 );

   tr->execute(
      "UPDATE accounts SET balance = balance + $1 "
      "WHERE id = $2",
      amount, to_id )
      .expect_rows_affected( 1 );
   tr->commit();
}
c->reset_deadline();
```

To start the budget after checkout instead, call `pool->connection()` and then `c->set_deadline()` with a fresh time point. The pool clears the deadline on return, including during exception unwinding.
On a retained connection, clear or replace the deadline on every path where you want subsequent work to have a fresh budget.
Time spent between calls counts. Expiry by itself runs no timer, sends no cancellation and leaves an idle connection open.

Synchronous statements, prepared statement management, transaction control and COPY startup check for expiry before submission and again after any conversion and send logging.
If the limit has passed, taoPQ throws `timeout_reached` before sending the command. This includes [committing a transaction](Transaction.md#committing-a-transaction).
The checks are cooperative. They cannot interrupt a callback, conversion, blocking libpq call or computation, or guarantee a return by a precise time.
Native libpq access, large object calls and cancellation dispatch have their own blocking behavior and ignore this setting.
An operation can finish processing a ready response. If it needs another wait after expiry, taoPQ closes the connection.
Blocking retrieval also checks between streamed results, and synchronous COPY checks between rows and chunks even when data is buffered.

## Deadlines in an event loop

Nonblocking attempts, [`query_stream::poll_next()`](Event-Loop.md#streaming-a-query) and `try_get_result()` leave timing to the application. Check the deadline before submitting work, around each wait and between batches of buffered results.
A timer cannot interrupt synchronous work such as DNS resolution or a user callback.
For [application-managed retries](Transaction.md#deadlines-and-backoff), include backoff in the same budget and check the deadline before each new attempt.

### Choosing an expiry policy

| Policy | How to apply it | Runnable example |
|---|---|---|
| Immediate abandonment | Remove the watch and destroy the pending query attempt. This closes the connection without requesting cancellation. | [Framework integrations](Integrations.md) |
| One budget for a sequence | Pass the same absolute deadline through connection setup, query execution and transaction completion. | [event_loop](../example/event_loop/main.cpp) |
| Graceful cancellation | Stop ordinary work at the execution deadline and allow time to recover the connection. | [cancellation](../example/cancellation/main.cpp) |

For several concurrent operations, check the earliest active deadline on each turn, as in the [multiplexed example](../example/multiplexed/main.cpp).

### Execution and cleanup deadlines

The [cancellation example](../example/cancellation/main.cpp) starts the query budget after opening the connection and starting a transaction.

```text
0 s       1 s                                               6 s
|-- run --|------------------- cleanup ---------------------|
Submit    Request cancellation                              Stop recovery
```

- **At one second**, if the query is pending, [request cancellation](Cancellation.md#graceful-cancellation) and keep processing the original response.
- **At six seconds**, if recovery is incomplete, remove socket registrations, abandon pending attempts and discard the connection.

Calculate both deadlines once. Dispatch, response processing and rollback share the same five seconds. Restarting the timer for each step would extend the total budget.
See [event-loop control flow](Event-Loop.md#execution-and-cleanup-deadlines) for the timer and socket callbacks.

## Errors and recovery

### Client and application deadlines

| When time runs out | Effect | Next step |
|---|---|---|
| Absolute deadline before synchronous statement submission | `tao::pq::timeout_reached`. No new command was sent. | Clear or replace the deadline. Check [transaction completion](#deadlines-during-transaction-completion) before rolling back. |
| Final synchronous polling timeout or expired absolute deadline during a required wait | taoPQ closes the connection and normally throws `timeout_reached`. | Obtain a new connection. Check the [commit outcome](Error-Handling.md#transaction-outcomes) if committing. |
| Application execution deadline | The query can still be running. | Request cancellation or abandon the attempt. |
| Cancellation dispatch deadline | A request may already have reached PostgreSQL. | Resolve the [query outcome](Cancellation.md#cancellation-outcomes). Discard the connection if a late request could affect later work. |
| Application cleanup deadline | Recovery may be incomplete. | Remove watches and discard the connection if work remains. For a submitted commit, [close and poll once more](Transaction.md#reporting-a-nonblocking-commit). |

An [experimental task group](Task-Groups.md#deadlines) reports `timeout_reached` to the completion callback on expiry.
An application timer alone never raises `tao::pq::timeout_reached`. The [example helpers](Event-Loop.md#waiting-in-the-examples) throw `std::runtime_error` on expiry.
In the cancellation example, `wait_until()` returns `false` instead so the caller can start cancellation.

### Deadlines during transaction completion

An expired deadline can prevent a new commit. Once required rollback begins, taoPQ must either finish recovery or close the connection.
The synchronous cases below apply when taoPQ detects expiry at a deadline check or times out waiting for I/O. It can still process a ready response.

| When the deadline expires | Consequence |
|---|---|
| Before synchronous `COMMIT` submission | `timeout_reached` leaves the transaction current. Clear or extend the deadline before committing or rolling back. |
| During a required wait for `COMMIT` confirmation | The connection closes. [`transaction_outcome_unknown`](Error-Handling.md#taopqtransaction_outcome_unknown) can contain the timeout as its nested cause. |
| During a required synchronous wait for [cleanup after confirmation](Transaction.md#cleanup-after-confirmation) | The connection closes. The confirmed outcome stands. |
| Before or during a direct call to [`rollback()`](Transaction.md#rollback-outcomes) | `timeout_reached` finishes the handle and closes the connection, even before sending rollback SQL. |
| During nonblocking transaction control | The application enforces the deadline. [Preserve a pending commit attempt](Event-Loop.md#handling-an-in-flight-commit) to report its outcome. |

Finishing a direct handle requires no transaction SQL. For an uncertain write, including a lost autocommit response, [reconcile the operation](Error-Handling.md#reconciling-an-uncertain-write) before replay.

### PostgreSQL timeouts

A server SQLSTATE is available only if the client receives the diagnostic. The exception names below are in `tao::pq`.

| Cause | Exception | SQLSTATE |
|---|---|---|
| Statement timeout or effective [explicit cancellation](Cancellation.md#query-cancellation) | `query_canceled` | `57014` |
| Lock timeout | `lock_not_available` | `55P03` |
| Idle in a transaction for too long | `idle_in_transaction_session_timeout` | `25P03` |
| Idle outside a transaction for too long | `idle_session_timeout` | `57P05` |
| Transaction timeout | `transaction_timeout` | `25P04` |

A SQLSTATE can have several causes. For example, `57014` cannot distinguish a statement timeout from a cancellation request, and `NOWAIT` can also produce `55P03`.
Use [structured diagnostics](Error-Handling.md#structured-diagnostics) for logging. Avoid basing recovery decisions on localized message text.

After a statement or lock timeout, consume the complete response and [check whether the connection is reusable](Error-Handling.md#connection-reuse-after-failure).
If you also requested cancellation, [finish dispatch](Cancellation.md#recovering-the-connection) before issuing another command, including rollback.

A terminated session requires a new connection and may surface as a `connection_error` before the server diagnostic arrives.

[Transaction retries](Transaction.md#failure-and-replay-rules) do not automatically replay timeouts or cancellations.
If the retry helper times out rolling back a failed attempt, [`rollback_failed`](Error-Handling.md#taopqrollback_failed) carries the original exception and the rollback timeout.
When an otherwise eligible retry runs out of time after recovery, `timeout_reached` retains the SQL error as a nested exception.
After a pipeline statement timeout on an open connection, [process all outstanding responses](Pipeline.md#cancellation-and-deadlines).

A server timeout reporting `57014` raises `query_canceled` during `table_reader::drain()` but counts as completed cleanup during [synchronous COPY reader cancellation or COPY writer abort](Bulk-Transfer.md#cancellation-and-abortion).
[Synchronous COPY cleanup](Bulk-Transfer.md#timeouts-and-deadlines) observes the absolute deadline, but cannot interrupt a blocking cancellation request already in progress.
For [nonblocking COPY](Nonblocking-COPY.md#stopping-a-transfer), budget separately for cleanup and any rollback.

## Connection pools

Choose the scope of a setting before applying it to a pool.

| Desired scope | How to configure it |
|---|---|
| Client waits on future checkouts, including [updates while the pool is in use](Connection-Pool.md#operation-timeout) | `pool->set_timeout( std::chrono::seconds( 5 ) )` |
| Server defaults for new sessions | Role or database defaults, libpq connection options or [pool initialization](Connection-Pool.md#initializing-new-connections) |
| One database transaction | `SET LOCAL` or `set_config(..., true)` inside that transaction |

Each checkout starts with the pool's client settings. If the [initializer](Connection-Pool.md#initializing-new-connections) changes the relative timeout, the borrower keeps that setting for this checkout.
The pool preserves PostgreSQL session state between borrowers unless [reset on checkout](Connection-Pool.md#resetting-sessions-on-checkout) is enabled.
A later borrower can [inherit a session-level change](Connection-Pool.md#what-later-borrowers-can-inherit) to `statement_timeout`. Consecutive calls to `pool->execute()` can also use different sessions.
Borrow once and use a database transaction for related work. An idle session timeout can close a pooled connection while no borrower is using it.

The relative timeout applies to individual operations. To cover the whole checkout, use [`pool->connection(deadline)`](Connection-Pool.md#checkout-with-a-deadline).
For transaction retries, [share one deadline across checkout, attempts and backoff](Connection-Pool.md#one-deadline-for-checkout-and-retries).

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
