# Timeouts and deadlines

For a query that should stop after two seconds, set PostgreSQL's `statement_timeout` to two seconds and give taoPQ a longer socket wait.
This gives the server time to report the cancellation and the client time to read it. If the client times out first, taoPQ closes the connection.
For a limit covering several operations, use an [application deadline](#one-deadline-for-a-request).

## Choosing a timeout

| Mechanism | What it limits | What happens on expiry |
|---|---|---|
| libpq `connect_timeout` | Synchronous connection establishment per host or address | libpq can try the next address or host |
| `connection::set_timeout()` | Socket waits within one synchronous operation | A final polling timeout closes the connection |
| `connection_pool::set_timeout()` | Default operation timeout on borrowed connections | Same behavior as the connection setting |
| PostgreSQL `statement_timeout` | One statement, including lock waits | PostgreSQL cancels the statement |
| PostgreSQL `lock_timeout` | Each individual lock acquisition attempt | PostgreSQL cancels the statement |
| PostgreSQL `idle_in_transaction_session_timeout` | Time waiting for the client inside an open transaction | PostgreSQL terminates the session |
| PostgreSQL `idle_session_timeout` | Time waiting for the client outside a transaction | PostgreSQL terminates the session |
| PostgreSQL `transaction_timeout` | Total transaction duration, including a single implicit transaction | PostgreSQL terminates the session |
| Application deadline | Work chosen by the application, such as checkout through commit | The application decides how to stop and recover |

Check the [server settings➚](https://www.postgresql.org/docs/17/runtime-config-client.html) available on your PostgreSQL version.
For example, `transaction_timeout` requires PostgreSQL 17 or newer. The [libpq version requirement](Requirements.md#database-requirements) applies to the client.

## Client-side waits

Use libpq's [`connect_timeout`➚](https://www.postgresql.org/docs/17/libpq-connect.html) for synchronous connection establishment.
The value is in seconds. With multiple hosts or addresses the total wait can exceed that value.
For [nonblocking establishment](Connection.md#nonblocking-connection-establishment), libpq ignores `connect_timeout`. Supply your own deadline.

Once connected, taoPQ waits indefinitely for socket readiness by default. To change the limit on an existing connection, pass a duration in milliseconds or a duration that converts to milliseconds.

```c++
using namespace std::chrono_literals;

connection->set_timeout( 5s );
connection->execute( "SELECT 42" );
connection->reset_timeout();
```

The setting persists until changed or reset. Each synchronous operation snapshots it and uses one steady-clock deadline across its waits and retries.
For example, `execute()` takes its timeout before submission. With separate `send()` and `get_result()` calls, each `get_result()` normally starts its own timeout.
See [statement execution](Transaction.md#statement-execution) and [connection timeouts](Connection.md#timeouts).

**Zero means different things on the client and server.** In taoPQ, zero or a negative duration requests an immediate readiness check at each wait.
Ready sockets can still make progress after the deadline. A final poll reporting timeout closes the connection and throws `tao::pq::timeout_reached`, subject to the [commit rules](#errors-and-recovery).
Use `reset_timeout()` for unlimited waits. A socket deadline cannot interrupt conversion, callbacks or other computation.

## Combining server and client timeouts

Use an explicit database transaction to apply [`SET LOCAL`➚](https://www.postgresql.org/docs/17/sql-set.html) to the work that follows.
In this example, a short lock wait protects the update from contention. A longer statement limit also covers execution after the lock is acquired.
The client allows extra time to receive PostgreSQL's response.

```c++
using namespace std::chrono_literals;

connection->set_timeout( 5s );
const auto tr = connection->transaction();
tr->execute( "SET LOCAL lock_timeout = '250ms'" );
tr->execute( "SET LOCAL statement_timeout = '2s'" );
tr->execute( "UPDATE accounts SET balance = balance + $1 WHERE id = $2", amount, id );
tr->commit();
```

The server settings revert on commit or rollback. The five-second client setting remains in effect.
Keep the transaction in a scope where an exception releases its last owner, or [roll back explicitly](Transaction.md#aborting-a-transaction) if you catch the error while holding it.

* PostgreSQL applies `lock_timeout` separately to each lock request. Several waits can add up. If both limits are enabled, keep `lock_timeout` shorter than `statement_timeout` so it can fire first.
* PostgreSQL starts measuring the statement when it receives the relevant protocol messages. Each statement gets its own limit. A value of zero disables the corresponding server timeout.
* Adjust these example limits for network latency, server scheduling and response size. The timers start independently, so the client can still time out before it receives a server error.

For a value supplied at runtime, bind a string with explicit units. The final `true` argument to [`set_config()`➚](https://www.postgresql.org/docs/17/functions-admin.html#FUNCTIONS-ADMIN-SET) gives the setting transaction-local scope.

```c++
using namespace std::chrono_literals;

const auto timeout = 250ms;
const auto tr = connection->transaction();
tr->execute( "SELECT set_config('statement_timeout', $1, true)",
             std::to_string( timeout.count() ) + "ms" );
tr->execute( "SELECT 42" );
tr->commit();
```

A direct transaction uses autocommit. A transaction-local setting made in a separate autocommit statement cannot govern the next statement.
Rolling back to a savepoint also undoes settings made after that savepoint. Releasing it leaves them in effect until the enclosing transaction ends.

## Errors and recovery

For ordinary statement execution, handle the following exceptions in `tao::pq`. A server SQLSTATE is available only if the client receives the diagnostic.

| Cause | Exception | SQLSTATE |
|---|---|---|
| Client polling timeout | `timeout_reached` | None |
| Statement timeout or effective [explicit cancellation](Connection.md#query-cancellation) | `query_canceled` | `57014` |
| Lock timeout | `lock_not_available` | `55P03` |
| Idle in a transaction for too long | `idle_in_transaction_session_timeout` | `25P03` |
| Idle outside a transaction for too long | `idle_session_timeout` | `57P05` |
| Transaction timeout | `transaction_timeout` | `25P04` |

A SQLSTATE can have several causes. For example, `57014` cannot distinguish a statement timeout from a cancellation request, and `NOWAIT` can also produce `55P03`.
Use [structured diagnostics](Error-Handling.md#structured-diagnostics) for logging. Avoid basing recovery decisions on localized message text.

* **Statement or lock timeout.** In autocommit, the connection can be reused after the complete error response is consumed. In a database transaction, call `tr->rollback()`. If the error occurred inside a savepoint, call `child->rollback()` to resume work in the parent.
* **Client polling timeout or session termination.** Obtain a new connection. A terminated session may surface as a `connection_error` before the server diagnostic arrives.
* **Unconfirmed commit.** If taoPQ attempted to send `COMMIT` and cannot determine the outcome, it throws [`transaction_outcome_unknown`](Error-Handling.md#taopqtransaction_outcome_unknown). A client timeout can be the nested cause. Reconcile the outcome on another connection before retrying.

Losing the connection after an autocommit write also leaves open the possibility that the write took effect.
[Transaction retries](Transaction.md#failure-and-replay-rules) do not automatically replay timeouts or cancellations.
For [pipelines](Transaction.md#pipeline-mode), consume skipped results and the synchronization marker. During [COPY writer abort](Bulk-Transfer.md#aborting-copy-and-handling-errors), any `57014` counts as completed cleanup.

## Connection pools

Choose the scope of a setting before applying it to a [pool](Connection-Pool.md#session-state).

| Desired scope | How to configure it |
|---|---|
| Client waits on future checkouts | `pool->set_timeout( std::chrono::seconds( 5 ) )` |
| Server defaults for new sessions | Role or database defaults, libpq connection options or [pool initialization](Connection-Pool.md#initializing-new-connections) |
| One database transaction | `SET LOCAL` or `set_config(..., true)` inside that transaction |

The pool reapplies its client settings at checkout. It preserves PostgreSQL session state between borrowers unless [reset on checkout](Connection-Pool.md#resetting-sessions-on-checkout) is enabled.
A committed session-level `SET statement_timeout = '2s'` can affect the next borrower of that session. Consecutive calls to `pool->execute()` can also use different sessions.
Borrow once and use a database transaction for related work. An idle session timeout can close a pooled connection while no borrower is using it.

The pool timeout covers neither the entire checkout nor synchronous libpq connection establishment.
Use [nonblocking checkout](Connection-Pool.md#nonblocking-checkout) to include checkout in an application deadline.

## One deadline for a request

A five-second limit on each statement can allow a sequence of statements to run for much longer than five seconds.
For one budget covering checkout, transaction start, queries and commit, calculate an absolute deadline once and pass it through the whole sequence.
The [event-loop example](../example/event_loop/main.cpp) does this for one request. The [multiplexed example](../example/multiplexed/main.cpp) checks deadlines across several sockets.

Nonblocking attempts and `try_get_result()` leave timing to the application. Check the deadline before submitting work, around each wait and between batches of buffered results.
Allow time for cleanup if you need to reuse the connection. A timer cannot interrupt synchronous work such as DNS resolution or a user callback.

* If cleanup time remains, request [nonblocking cancellation](Connection.md#nonblocking-query-cancellation). Drive both the cancellation attempt and the original response to completion. The command can finish before cancellation reaches it. Roll back a failed transaction before reuse.
* At a hard deadline, remove socket registrations and [close the connection](Connection.md#closing-a-connection). If a commit attempt is pending, [poll it once more](Transaction.md#ownership-and-recovery) to obtain the confirmed or uncertain outcome.

See [event-loop deadlines](Connection.md#notifications-and-deadlines) for the distinction between stopping submission, ending a wait and abandoning work.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
