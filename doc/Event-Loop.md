# Event Loop

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

To open a connection without using taoPQ's blocking waits, start an attempt and poll it immediately.
This example uses [`complete()` and `check_deadline()`](../example/attempt.hpp) from the examples. Include `<tao/pq.hpp>` and the helper header. Supply a [connection string](Connection.md#connection-strings) as `info` and an absolute `deadline` in libpq microseconds.

```c++
check_deadline( deadline );
auto attempt = tao::pq::connection::connect_start( info );
const auto connection = complete( attempt, deadline );
check_deadline( deadline );
```

The helper waits with `PQsocketPoll()`. In an event loop, [register the requested events](#readiness-and-event-triggering) and resume from a callback.

[Poll an attempt](#polling-an-attempt) · [Drive a query](#driving-a-query) · [Handle concurrent work](#multiple-concurrent-operations) · [Set deadlines](#notifications-and-deadlines)

## Managing sockets and lifetimes

The [runnable example](../example/event_loop/main.cpp) opens and reuses a pooled connection, prepares and describes a statement, then executes it in a transaction. It uses [one deadline](#notifications-and-deadlines) for the entire sequence, including commit, rollback on failure and optional statement deallocation.

> [!WARNING]
> The socket is borrowed. Never close it yourself. Remove registrations before closing or releasing the connection.

Keep an owning reference to each transaction until you explicitly finish it. A pipeline or COPY operation can temporarily keep its parent alive.
If a nonblocking operation releases the last owner of a transaction that needs rollback, taoPQ [closes the connection](Transaction.md#transaction-destruction) and reports `transaction.abandoned` instead of waiting for rollback.
Keep the objects in use [alive throughout each call](Callbacks.md#lifetime-during-calls). Callbacks and parameter conversions run synchronously on the calling thread. Blocking work in either can stall the event loop.

## Polling an attempt

Use the same protocol for every attempt and for COPY startup. The start operation selects the return type of `poll()`.

| Start | Handle | `poll()` result when ready |
|---|---|---|
| [`connection::connect_start`](Connection.md#nonblocking-connection-establishment) | `connection_attempt` | `std::shared_ptr<connection>` |
| [`pool->connection_start`](Connection-Pool.md#nonblocking-checkout) | `connection_pool_attempt` | `std::shared_ptr<connection>` |
| [`transaction_start` or `subtransaction_start`](Transaction.md#nonblocking-transaction-control) | `transaction_attempt` | `std::shared_ptr<transaction>` |
| [`commit_start` or `rollback_start`](Transaction.md#ownership-and-recovery) | `transaction_finish_attempt` | `true` |
| [`prepare_start`, `describe_start` or `deallocate_start`](Prepared-Statements.md#nonblocking-prepared-statement-management) | `prepare_attempt`, `describe_attempt` or `deallocate_attempt` | Engaged optional containing `prepared` or `result`, or `true` for deallocation |
| [`cancel_start`](Cancellation.md#nonblocking-query-cancellation) | `cancel_attempt` | `true` for dispatch, original query still needs a response |
| [`table_reader::start` or `table_writer::start`](Nonblocking-COPY.md) | `nonblocking_table_reader` or `nonblocking_table_writer` | `true` for readiness. Continue with the transfer. |

Include `<tao/pq.hpp>` or the individual attempt header.
The value returned by `interest() const` is defined in `<tao/pq/socket_interest.hpp>`.

```c++
namespace tao::pq
{
   struct socket_interest
   {
      int socket;
      bool read;
      bool write;
   };
}
```

1. Call `poll()` **immediately** after starting. A nonempty pointer, an engaged optional or `true` means success.
2. On an incomplete result, call `interest()`. This returns a snapshot by value without advancing the operation or performing network I/O.
3. Register the borrowed socket for the requested events. At least one flag is set. When both are set, **either event** is enough to resume.
4. Remove or disable the registration before polling again. Retrieve a fresh interest after every incomplete step. Both the descriptor and the flags can change. [Recheck readiness](#readiness-and-event-triggering) even when neither changes.

| Operation | Requested events |
| --- | --- |
| [Connection](Connection.md#nonblocking-connection-establishment), [pool checkout](Connection-Pool.md#nonblocking-checkout), [cancellation](Cancellation.md#nonblocking-query-cancellation) | Write initially, then read or write for establishment and cancellation. An idle checkout completes immediately unless [reset](Connection-Pool.md#resetting-sessions-on-checkout) is required. Reset requests read, plus write while output needs flushing. |
| [Transaction control](Transaction.md#nonblocking-transaction-control), [prepared statements](Prepared-Statements.md#nonblocking-prepared-statement-management), [COPY](Nonblocking-COPY.md#nonblocking-copy) | Read, plus write while output needs flushing. |

The [example helpers](../example/attempt.hpp) use one absolute deadline. `check_deadline()` throws `std::runtime_error` on expiry.
`wait_for_socket()` checks the deadline before and after the blocking `PQsocketPoll()` call.
`complete()` polls immediately and checks the deadline even when no wait is needed.
It unwraps a successful optional and returns other completion values directly.

Check the deadline **before** calling a start function. It can submit work before `complete()` gets control.
Use [separate handling for an in-flight commit](Transaction.md#ownership-and-recovery) to preserve its outcome.

<!-- source: example/attempt.hpp -->
```c++
auto complete( auto&& attempt,
               const pg_usec_time_t deadline )
{
   while( true ) {
      check_deadline( deadline );
      if( auto value = attempt.poll() ) {
         if constexpr( requires { value.has_value(); } ) {
            return std::move( *value );
         }
         else {
            return value;
         }
      }

      // Each poll can change the socket and flags.
      wait_for_socket( attempt.interest(), deadline );
   }
}
```

Only the example's `wait_for_socket()` waits for readiness. In an event loop, retain the attempt and resume from a readiness callback. Manage your own deadline.
Never close the borrowed descriptor yourself. Remove registrations before abandonment or closing the connection.

### Attempt lifetime

Each attempt exclusively owns its operation. Serialize access to the handle.
You can move it between calls, including after `poll()` returns pending. Continue polling through the new owner.
Keep the handle alive and in place throughout each call. Callbacks must not move, overwrite or destroy the active handle.
If a callback requests abandonment, record the request and let `poll()` finish. Handle any result or exception. If the operation is still pending, remove its registrations before destroying the handle.

Success and terminal failures consume single-operation attempts.
Calling `poll()` or `interest()` on a moved-from or consumed attempt throws `std::logic_error`.
For COPY, successful startup leaves the handle ready for transfer. When a later step needs I/O, use `interest()` and repeat that step.
Keeping a completed prepared statement attempt, transaction attempt or COPY handle alive does not retain a pool checkout. A transaction returned by a successful start still owns its connection.
See each operation's documentation for abandonment and recovery, especially [commit outcomes](Transaction.md#ownership-and-recovery).

`connection::socket()` returns a borrowed descriptor owned by libpq. It throws `tao::pq::connection_error` if no descriptor is available, including after closure.

## Readiness and event triggering

**Prefer level-triggered readiness.** After an incomplete step, your adapter must resume the operation if any requested event is already ready or becomes ready later.
An incomplete `poll()` does not guarantee that the socket reached `EAGAIN`. For example, [libpq can return from an input read](https://github.com/postgres/postgres/blob/REL_17_STABLE/src/interfaces/libpq/fe-misc.c#L675-L695) while more bytes remain readable. A persistent edge-triggered watch may then see no further transition.

| Mechanism | After an incomplete step |
|---|---|
| `select()`, `poll()`, `PQsocketPoll()` or level-triggered `epoll` | Wait again with the current descriptor and flags. The wait checks existing readiness. |
| One-shot registration | Rearm after each delivery, even for unchanged interests. |
| Edge-triggered registration | Use a registration that reevaluates current readiness, or arm first and then recheck readiness. If ready, queue a continuation and coalesce duplicate notifications. |

One-shot controls how many notifications a registration delivers. Edge triggering controls when it delivers them. If both apply, satisfy both rules.
On Linux, [`epoll`](https://man7.org/linux/man-pages/man7/epoll.7.html) reevaluates readiness when you rearm an existing `EPOLLONESHOT` watch with `EPOLL_CTL_MOD`. Register a replacement socket separately.
Never read the borrowed socket directly. [`PQconsumeInput()`](https://www.postgresql.org/docs/17/libpq-async.html#LIBPQ-PQCONSUMEINPUT) reports success or failure, so looping until it returns zero would wait for an error.

### One-shot adapter

This pseudocode assumes a one-shot watch that checks current readiness and queues callbacks for later dispatch. Call `advance()` once immediately. Keep the attempt and a deadline timer in the operation's state.
Use this pattern for attempts that can be abandoned on expiry. Handle [a submitted commit](Transaction.md#ownership-and-recovery) separately.

```pseudocode
advance():
    disable_previous_watch()
    try:
        check_deadline(deadline)
        value = attempt.poll()
        if complete(value):
            finish(value)
            return
        interest = attempt.interest()
        watch_once(
            interest.socket, interest.read,
            interest.write, advance)
    catch error:
        fail(error)
```

Resume on either requested event. On hangup or socket error, let the operation observe the connection state.
Serialize callbacks for each operation. On completion, failure or abandonment, cancel the watch and timer before releasing the attempt.
Queued callbacks can outlive a registration. Use a weak reference to the operation and a registration generation number to ignore stale callbacks, including after descriptor reuse.

### Buffered data and fairness

**Nonblocking operations avoid waiting for socket readiness. They have no fixed work or execution-time bound.**
One call can process a large amount of data when the socket stays ready or libpq has buffered input. Allocations, conversions and application callbacks run on the calling thread.

| Operation | Work in one call | How to limit the work |
|---|---|---|
| `send()` | Convert and submit all parameters | Bound parameter sizes |
| `try_get_result()` | Process a large result and deliver notifications | [Stream rows or chunks](Transaction.md#streaming-query-results) and limit the number processed per turn |
| COPY `insert()`, `insert_raw()` and writer `poll()` | Serialize or copy an insertion and send multiple chunks | [Bound row and buffer sizes](Nonblocking-COPY.md#writing-without-waiting) and pause the producer during backpressure |
| COPY `try_drain()` | Discard all available COPY data | [Discard raw chunks incrementally](Nonblocking-COPY.md#reading-in-batches) |
| Rollback attempt `poll()` | Drain buffered results before sending rollback SQL | When practical, consume pending results in batches before starting [rollback](Transaction.md#nonblocking-transaction-control) |
| Notification delivery | Invoke handlers for all available notifications | Keep handlers short and queue expensive work separately |
| [Pool checkout](Connection-Pool.md#nonblocking-checkout) | Inspect and discard multiple idle connections | Limit the idle pool size and keep validation cheap |

An application budget controls when to yield **between calls**. It cannot interrupt a single large conversion, a rollback poll or a batch of callbacks inside taoPQ.

Socket readiness only describes the operating system's buffers. libpq may already hold more rows, pipeline results, COPY data or notifications even when the socket is quiet.
After processing an item, try the next expected item before waiting. Respect [per-query streaming mode selection](Pipeline.md#pipeline-mode) before parsing the next pipeline response.
For example, a callback can process up to 64 rows. If it reaches that budget, post a continuation to the event loop so other work gets a turn. If the consumer pauses, post it when the consumer is ready again.
The continuation should try buffered work immediately. Register socket interest only when the step needs I/O. Repeatedly polling an incomplete operation without checking readiness can spin.

## Multiple concurrent operations

The [multiplexed example](../example/multiplexed/main.cpp) opens three connections concurrently on one thread.
Connection B holds a transaction-level advisory lock. A requests the same lock while B streams a query in chunks and C reads COPY rows.
After both streams finish, B rolls back its read-only work. The loop continues to drive both the rollback and A's query until both complete.
Waiting for A alone would prevent B from releasing the lock.

The [polling helper](../example/multiplexed/poll.hpp) uses `poll()` on POSIX and `WSAPoll()` on Windows. It belongs to the example and is not installed with taoPQ.
Each operation starts ready. Give every ready operation one turn, then rebuild the list of sockets.

| Outcome of one step | Next turn |
|---|---|
| An attempt is pending | Copy its current `interest()`, including the descriptor. Resume on either requested event, error or hangup. |
| A manual query needs I/O | Watch for input and, if `try_flush()` returns `false`, also for writable space. Call `consume_input()` on delivery. |
| The processing budget is exhausted | Keep the operation ready. Check the other sockets with a zero timeout before continuing locally. |
| Work completes or fails | Remove the registration before releasing the operation and its owners. |

The example processes at most one query chunk and 128 COPY rows per turn. Its [query helper](../example/multiplexed/query.hpp) handles individual `SELECT` statements, including streamed results.
The loop borrows the operation records for one call to `next_turn()`. Each record stores a copy of the requested events and a borrowed descriptor. Keep the corresponding attempt, connection and transaction alive.
The loop dispatches readiness to the original records before running any application code. It retains no descriptor list across turns, so an old event cannot be delivered to a new owner of the same descriptor.

Check the earliest active deadline on every turn, even during continuous progress. With no local work, wait only until that deadline. Recompute the remaining time after an interrupted wait.
The example gives the whole sequence ten seconds and exits on failure. For independent operations, give each its own deadline and handle expiry or failure for the affected operation. Remove its watch, then [recover or close its connection](Error-Handling.md) and continue servicing the others.
An expired application deadline does not cancel server work automatically.

[Nonblocking cancellation](Cancellation.md#query-cancellation) needs a separate registration for the cancellation attempt. Keep driving the original query as well.
Either can finish first. Settle both before reusing the connection and roll back a failed transaction.
A [pool checkout](Connection-Pool.md#nonblocking-checkout) can complete on the first poll without any socket registration.

## Driving a query

Use these operations on the connection that owns the pending query. The transaction or pipeline owns result retrieval.
Competing manual I/O during an exclusive attempt or COPY operation throws `std::logic_error`.

| Call | Effect without waiting for readiness |
|---|---|
| `socket() const → int` | Borrow the descriptor. Remove registrations before releasing it. |
| `try_flush() → bool` | `true` when all output has been written, `false` when the socket still needs write readiness. |
| `consume_input() → void` | Read available input into libpq. Call on read readiness even when output is pending. |
| `is_busy() const → bool` | Check whether libpq needs more input. This can process buffered data. |
| `try_get_result() → std::optional<result>` | On the current transaction or pipeline, [consume one available result](Transaction.md#nonblocking-result-retrieval) or report that work is pending. |

`connection::try_flush()` tries to write buffered client output without waiting for socket readiness.
It returns `true` when the output buffer is empty, including when it was already empty. It returns `false` while output remains buffered.
An empty buffer does not confirm that PostgreSQL received, executed or committed a command.

1. Obtain a connection, optionally through [nonblocking connection establishment](Connection.md#nonblocking-connection-establishment). Keep the connection and transaction alive for the entire query.
2. Check the submission deadline and call `tr->send(...)` once. Advance immediately, before waiting for a socket event.
3. Call `connection->try_flush()`. Try [`tr->try_get_result()`](Transaction.md#nonblocking-result-retrieval) even if no socket event has fired.
4. If more input is needed, watch for **reading at all times** and **writing only while output remains**. When readable, call `consume_input()` before advancing again. When writable, advance again to retry the flush.
5. Process each result. Stop when you have consumed the full response or all expected pipeline groups. If you expect more results, try the buffered input again before waiting.

PostgreSQL may need to send data before it can read the rest of a query. Watching exclusively for writing can stall both ends.
Remove write interest once the output buffer is empty to avoid a busy loop. See [libpq's asynchronous command interface](https://www.postgresql.org/docs/17/libpq-async.html).

If libpq reports a [transport failure](Error-Handling.md#transport-failures) during `try_flush()` or `consume_input()`, taoPQ invalidates the connection before the exception reaches you.
Remove socket registrations and release the failed connection. Its `underlying_raw_ptr()` is now null. Calling either method on a closed connection throws `tao::pq::connection_error` without invoking libpq.

For an ordinary, non-streaming query, a readiness callback can use a function like this. Pass `readable = false` for the initial call and for write-only events.
The caller registers the next interests only when the function returns `std::nullopt`.

```c++
auto advance( tao::pq::transaction& tr,
              bool readable,
              bool& watch_write )
   -> std::optional< tao::pq::result >
{
   const auto& c = tr.connection();
   if( readable ) {
      c->consume_input();
   }

   watch_write = !c->try_flush();
   return tr.try_get_result();
}
```

For a [stream](Transaction.md#streaming-query-results) or [pipeline](Pipeline.md#pipeline-mode), follow the [buffered data and fairness rules](#buffered-data-and-fairness) after each result.

**Watch for writes only when `try_flush()` returns false.** See also [migrating event loops and callbacks](Migration.md#event-loops-and-callbacks).

## Notifications and deadlines

For an [idle listening connection](Notifications.md#receiving-a-notification), process any buffered notifications with `dispatch_notifications()` before waiting.
On read readiness, call `read_and_dispatch_notifications()`, or call `consume_input()` followed by `dispatch_notifications()`.
These explicit delivery calls propagate handler exceptions. During queries, `try_get_result()` uses [automatic delivery](Notifications.md#asynchronous-notifications) and saves handler failures separately.
Callbacks, including logging and notice handlers, run synchronously. Keep them short and avoid blocking I/O.

Use your own timer. A zero [connection timeout](Connection.md#timeouts) can still close the connection on a blocking operation.
Decide what expiry means for your application. The [event-loop example](../example/event_loop/main.cpp) and [COPY example](../example/nonblocking_copy/main.cpp) use one absolute deadline for all three decisions, with no extra time for cleanup.

| Policy | What the examples do |
|---|---|
| Wait deadline | Check the time before and after each socket wait. Pass the original deadline to every wait. |
| Submission deadline | Check before starting each operation, including `commit_start()`. Skip optional cleanup when time has run out. |
| Hard deadline | Stop advancing ordinary work, abandon unfinished attempts and close the connection when needed. For a submitted commit, close and poll once more to report the outcome. |

Check **before** calling a start function. C++ evaluates the arguments to `complete()` before entering it, so the command may already be on its way to PostgreSQL by the time the helper checks the clock.

```c++
check_deadline( deadline );
const auto tr = complete(
   connection->transaction_start(), deadline );
```

Check the deadline during [buffered processing](#buffered-data-and-fairness) too. A series of immediately successful calls can run without a single socket wait.
These checks are cooperative. They cannot interrupt a libpq call, conversion or callback already executing.

For graceful cancellation, drive a [nonblocking cancellation attempt](Cancellation.md#nonblocking-query-cancellation) on its own socket while continuing to read the original response.
For a hard deadline, [close the connection](Connection.md#closing-a-connection). Closing it cannot establish whether a write took effect.

For [nonblocking transaction control](Transaction.md#nonblocking-transaction-control), use `transaction_start()`, `subtransaction_start()`, `commit_start()` and `rollback_start()`.
For [nonblocking prepared statement management](Prepared-Statements.md#nonblocking-prepared-statement-management), use `prepare_start()`, `describe_start()` and `deallocate_start()`.
Both groups of attempts handle socket I/O internally. Call their `poll()` immediately and on each readiness event.
For [nonblocking COPY](Nonblocking-COPY.md#nonblocking-copy), use `table_reader::start()` or `table_writer::start()`. After startup, resume the pending read, write or finish step on each readiness event.
Synchronous pool checkout, synchronous transaction and prepared statement methods, synchronous COPY and automatic rollback of synchronously created transactions can still wait.
[Transactions and savepoints started nonblockingly](Transaction.md#transaction-destruction) close the connection if abandoned.
For an event-driven autocommit query, use a direct transaction and keep it alive until the response is complete.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
