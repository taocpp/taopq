# Timeouts and deadlines

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

[Limit a statement](#limiting-a-statement) · [Limit lock waits](#combining-server-and-client-timeouts) · [Limit a whole request](#one-deadline-for-a-request) · [Configure a pool](#connection-pools) · [Recover after expiry](#errors-and-recovery)

## Limiting a statement

For a query that should stop after two seconds, set PostgreSQL's `statement_timeout` to two seconds and give taoPQ a longer socket wait.
This gives the server time to report the cancellation and the client time to read it. If the client times out first, taoPQ closes the connection.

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

## Choosing a timeout

### Connection and checkout limits

| Mechanism | What it limits | What happens on expiry |
|---|---|---|
| libpq `connect_timeout` | Establishment without a taoPQ deadline, per host or address | libpq can try the next address or host |
| `connection::create(info, deadline)` or `pool->connection(deadline)` | Establishment or checkout and subsequent synchronous work | Acquisition throws `timeout_reached` on expiry |
| `connection::set_timeout()` | Socket waits within one synchronous operation | A final polling timeout closes the connection |
| `connection::set_deadline()` | Synchronous operations on one connection until changed or cleared | Reject a new submission or close a connection with unfinished work |
| [`transaction_retry_options::deadline`](Transaction.md#one-deadline-across-attempts) | All attempts, including checkout, rollback and backoff | Stop retries and preserve confirmed commit outcomes |
| `connection_pool::set_timeout()` | Default operation timeout on borrowed connections | Same behavior as the connection setting |

### PostgreSQL limits

| Mechanism | What it limits | What happens on expiry |
|---|---|---|
| PostgreSQL `statement_timeout` | One statement, including lock waits | PostgreSQL cancels the statement |
| PostgreSQL `lock_timeout` | Each individual lock acquisition attempt | PostgreSQL cancels the statement |
| PostgreSQL `idle_in_transaction_session_timeout` | Time waiting for the client inside an open transaction | PostgreSQL terminates the session |
| PostgreSQL `idle_session_timeout` | Time waiting for the client outside a transaction | PostgreSQL terminates the session |
| PostgreSQL `transaction_timeout` | Total transaction duration, including a single implicit transaction | PostgreSQL terminates the session |

For an application deadline, choose which work to cover, such as checkout through commit. The application decides how to stop and recover.

Check the [server settings➚](https://www.postgresql.org/docs/17/runtime-config-client.html) available on your PostgreSQL version.
For example, `transaction_timeout` requires PostgreSQL 17 or newer. The [libpq version requirement](Requirements.md#database-requirements) applies to the client.

## Client-side waits

Use libpq's [`connect_timeout`➚](https://www.postgresql.org/docs/17/libpq-connect.html) for synchronous connection establishment without a taoPQ deadline.
The value is in seconds. With multiple hosts or addresses the total wait can exceed that value.
With [`create(info, deadline)`](Connection.md#connection-establishment-with-a-deadline), taoPQ uses one absolute limit across hosts and addresses. libpq ignores `connect_timeout` on this path.
For [nonblocking establishment](Connection.md#nonblocking-connection-establishment), the application manages the deadline itself.

Once connected, taoPQ waits indefinitely for socket readiness by default. To change the limit on an existing connection, pass a duration in milliseconds or a duration that converts to milliseconds.

```c++
using namespace std::chrono_literals;

connection->set_timeout( 5s );
connection->execute( "SELECT 1" );
connection->reset_timeout();
```

The setting persists until changed or reset. Each synchronous operation snapshots it and uses one steady-clock deadline across its waits and retries.
For example, `execute()` takes its timeout before submission. With separate `send()` and `get_result()` calls, each `get_result()` starts its own timeout, including when reading successive rows or chunks.
See [statement execution](Transaction.md#statement-execution) and [connection timeouts](Connection.md#timeouts).

**Zero means different things on the client and server.** In taoPQ, zero or a negative duration requests an immediate readiness check at each wait.
Ready sockets can still make progress after the relative timeout elapses. A final poll reporting timeout closes the connection and throws `tao::pq::timeout_reached`, subject to the [commit rules](#errors-and-recovery).
Use `reset_timeout()` to remove the relative limit. A socket deadline cannot interrupt conversion, callbacks or other computation.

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
* PostgreSQL starts measuring the statement when it receives the relevant protocol messages. Each statement gets its own limit. A value of zero disables the corresponding server timeout.
* Adjust these example limits for network latency, server scheduling and response size. The timers start independently, so the client can still time out before it receives a server error.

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

## Errors and recovery

For ordinary statement execution, handle the following exceptions in `tao::pq`. A server SQLSTATE is available only if the client receives the diagnostic.

| Cause | Exception | SQLSTATE |
|---|---|---|
| Client polling timeout or absolute deadline expiry | `timeout_reached` | None |
| Statement timeout or effective [explicit cancellation](Cancellation.md#query-cancellation) | `query_canceled` | `57014` |
| Lock timeout | `lock_not_available` | `55P03` |
| Idle in a transaction for too long | `idle_in_transaction_session_timeout` | `25P03` |
| Idle outside a transaction for too long | `idle_session_timeout` | `57P05` |
| Transaction timeout | `transaction_timeout` | `25P04` |

A SQLSTATE can have several causes. For example, `57014` cannot distinguish a statement timeout from a cancellation request, and `NOWAIT` can also produce `55P03`.
Use [structured diagnostics](Error-Handling.md#structured-diagnostics) for logging. Avoid basing recovery decisions on localized message text.

* **Statement or lock timeout.** In autocommit, the connection can be reused after the complete error response is consumed. In a database transaction, call `tr->rollback()`. If the error occurred inside a savepoint, call `child->rollback()` to resume work in the parent.
* **Expiry before synchronous submission.** No new command was sent. Clear or replace the deadline before continuing. An active transaction still needs to finish. [Rollback](Transaction.md#aborting-a-transaction) with an expired deadline closes the connection.
* **Expiry during unfinished work.** A blocking read, COPY transfer or rollback that runs out of time closes the connection. A write may have taken effect.
* **Client polling timeout or session termination.** Obtain a new connection. A terminated session may surface as a `connection_error` before the server diagnostic arrives.
* **Unconfirmed commit.** If taoPQ attempted to send `COMMIT` and cannot determine the outcome, it throws [`transaction_outcome_unknown`](Error-Handling.md#taopqtransaction_outcome_unknown). A client timeout can be the nested cause. Reconcile the outcome on another connection before retrying.

Losing the connection after an autocommit write also leaves open the possibility that the write took effect.
[Transaction retries](Transaction.md#failure-and-replay-rules) do not automatically replay timeouts or cancellations.
When an otherwise eligible retry runs out of time after recovery, `timeout_reached` retains the SQL error as a nested exception.
For [pipelines](Pipeline.md#pipeline-mode), consume skipped results and the synchronization marker. During [COPY writer abort](Bulk-Transfer.md#aborting-copy-and-handling-errors), any `57014` counts as completed cleanup.

## Connection pools

Choose the scope of a setting before applying it to a [pool](Connection-Pool.md#session-state).

| Desired scope | How to configure it |
|---|---|
| Client waits on future checkouts | `pool->set_timeout( std::chrono::seconds( 5 ) )` |
| Server defaults for new sessions | Role or database defaults, libpq connection options or [pool initialization](Connection-Pool.md#initializing-new-connections) |
| One database transaction | `SET LOCAL` or `set_config(..., true)` inside that transaction |

Each checkout starts with the pool's client settings. If the [initializer](Connection-Pool.md#initializing-new-connections) changes the relative timeout, the borrower keeps that setting for this checkout.
The pool preserves PostgreSQL session state between borrowers unless [reset on checkout](Connection-Pool.md#resetting-sessions-on-checkout) is enabled.
A session-level change to `statement_timeout` can affect the next borrower of that session. Consecutive calls to `pool->execute()` can also use different sessions.
Borrow once and use a database transaction for related work. An idle session timeout can close a pooled connection while no borrower is using it.

The relative timeout applies to individual operations. To cover the whole checkout, use [`pool->connection(deadline)`](Connection-Pool.md#checkout-with-a-deadline).

## One deadline for a request

A five-second limit on each statement can allow a sequence of statements to run for much longer than five seconds.
Pass a `steady_clock` deadline to checkout. Here checkout and the transaction share five seconds. Each subsequent transaction operation also has a two-second socket wait limit.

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

For event loops, calculate an absolute deadline once and pass it through the whole sequence.
The [event-loop example](../example/event_loop/main.cpp) does this for one request. The [multiplexed example](../example/multiplexed/main.cpp) checks deadlines across several sockets.

Nonblocking attempts and `try_get_result()` leave timing to the application. Check the deadline before submitting work, around each wait and between batches of buffered results.
Allow time for cleanup if you need to reuse the connection. A timer cannot interrupt synchronous work such as DNS resolution or a user callback.

* If cleanup time remains, request [nonblocking cancellation](Cancellation.md#nonblocking-query-cancellation). Drive both the cancellation attempt and the original response to completion. The command can finish before cancellation reaches it. Roll back a failed transaction before reuse.
* At a hard deadline, remove socket registrations and [close the connection](Connection.md#closing-a-connection). If a commit attempt is pending, [poll it once more](Transaction.md#ownership-and-recovery) to obtain the confirmed or uncertain outcome.

See [event-loop deadlines](Event-Loop.md#notifications-and-deadlines) for the distinction between stopping submission, ending a wait and abandoning work.

## Related pages

- <a name="migrating-calls-that-passed-a-start-time"></a>[Migrating result and synchronization timeouts](Migration.md#migrating-calls-that-passed-a-start-time)

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
