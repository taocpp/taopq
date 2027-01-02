# Test coverage

[Maintenance](README.md)

Choose a behavior below. Each test name links to its source and doubles as
a CTest name. A *unit* test runs without a server. For other tests, use a
[dedicated database](../doc/Development.md#full-suite). Some tests use
`pg_terminate_backend()` from a second session with the same role to
disconnect their own blocked or idle backend.

After [building](../doc/Development.md#unit-tests), run a selection with
`ctest --preset dev -R '^(parameter_type|parameter)$'`. See
[Adding a test](Testing.md#adding-a-test) to rebuild just one target.

- **Conversion** · [Allocation and binding](#allocation-and-binding) · [Result conversions](#result-conversions) · [COPY](#copy)
- **Execution** · [Transactions and retries](#transactions-retries-and-prepared-statements) · [Pool lifecycle](#pool-lifecycle) · [Nonblocking I/O](#nonblocking-io-and-pipelines)
- **Failure paths** · [Cancellation and callbacks](#cancellation-and-callbacks) · [Transport and recovery](#transport-deadlines-and-recovery) · [Diagnostics](#diagnostics)

## Allocation and binding

| Behavior | Tests |
|---|---|
| Range size limits, single-pass traversal and rollback | [`parameter_type`](../test/unit/parameter_type.cpp) (unit), [`parameter`](../test/integration/parameter.cpp) |
| Traits overload selection during direct execution, dynamic binding and mixed submission | [`parameter_type`](../test/unit/parameter_type.cpp) (unit), [`parameter`](../test/integration/parameter.cpp) |
| Binary length errors and parameter positions in direct and dynamic bindings | [`parameter_type`](../test/unit/parameter_type.cpp) (unit), [`parameter`](../test/integration/parameter.cpp) |
| Statement types for execution and prepared statement management, name diagnostics and compile-time literal validation | [`prepared_name`](../test/unit/prepared_name.cpp) (unit) |
| Allocation failures and reuse | [`pool_allocation`](../test/integration/pool_allocation.cpp) |
| Placeholder numbering, row grouping, limits and repeated positions | [`placeholder`](../test/unit/placeholder.cpp) (unit), [`parameter`](../test/integration/parameter.cpp) |
| Text lengths, embedded zeros and prepared execution | [`parameter_traits`](../test/unit/parameter_traits.cpp) (unit), [`text_input`](../test/integration/text_input.cpp) |
| Binary snapshots, empty values, NULL and logging | [`prepared`](../test/integration/prepared.cpp), [`log`](../test/integration/log.cpp) |
| Custom traits, captured values and both COPY writers | [`parameter_serialization`](../test/integration/parameter_serialization.cpp), [`copy_stream`](../test/integration/copy_stream.cpp) |
| Array and chrono ownership, escaping and nullable elements | [`parameter_traits_array`](../test/unit/parameter_traits_array.cpp) (unit), [`parameter_traits_chrono`](../test/unit/parameter_traits_chrono.cpp) (unit), [`chrono_types`](../test/integration/chrono_types.cpp) |
| 99-member boundary, bit-fields and bounded arrays | [`parameter_traits_aggregate`](../test/unit/parameter_traits_aggregate.cpp) (unit), [`text_input`](../test/integration/text_input.cpp) |

**Explicit text lengths.** [Run both configurations](Testing.md#testing-explicit-text-lengths)
with the libpq you intend to deploy. Binding the first four bytes of `12345` must yield `1234` in ordinary and
prepared queries. This catches both scanning to the terminator and treating
text as binary. Even an empty dynamic list exercises the fallback path when explicit lengths are enabled.

**Allocation boundaries.** Measure up to the send callback, after checkout
for pooled calls. Combined lists cross from inline storage at 16 positions
to one buffer allocation at 17. Mixing in an integer, a string or raw
binary data must require no extra owners. Empty appends must allocate nothing. Compare sized ranges with
variadic binding at equal initial capacity to exclude setup costs.

**Rollback and lifetime.** Fail allocation, conversion and iteration during
binding, then execute the previous bindings. Keep self-binding and aliased
lists in scope. An oversized pack must fail before invoking a conversion.
A prepared pipeline send must borrow temporary binary data through the send
and allow the list to be reset before retrieval. Reuse a single buffer in a
loop and check that each `bind()` preserves its own value. Copies and moves of
dynamic lists must preserve captured values after the original inputs and
source list are destroyed.

**Mixed widths.** Check the SQL position limit before conversion and preserve argument
order on retry. Both COPY writers must accept the next row after a failed
conversion. The [parameter limit tests](../test/unit/parameter_type_limits.cpp)
check the SQL limit using declared widths without expanding every column.

## Result conversions

| Behavior | Tests |
|---|---|
| Numeric errors, array positions and truncated previews | [`result_traits`](../test/unit/result_traits.cpp) (unit) |
| Field positions, source locations and diagnostic lifetime | [`result`](../test/integration/result.cpp) |
| Stored text lengths through slices and nested conversions | [`result`](../test/integration/result.cpp) |
| Width overflow and competing row overloads | [`result_type`](../test/unit/result_type.cpp) (unit), [`aggregate`](../test/integration/aggregate.cpp) |
| Rows, fields, iterators and borrowing typed views across result assignment, swap and destruction, and release by the last owner | [`result`](../test/integration/result.cpp), [returning a field from a task](../test/integration/task_attempts.cpp) |
| Typed views borrowing shared data and retaining temporary results | [`iterator`](../test/integration/iterator.cpp) |
| Subnormal rounding, locale and PostgreSQL round trips | [`floating_point`](../test/unit/floating_point.cpp) (unit), [`floating_point_parameters`](../test/integration/floating_point_parameters.cpp) |
| Allocation-free integer conversion with long column names | [`pool_allocation`](../test/integration/pool_allocation.cpp) |

[Conversion diagnostics](../doc/Result-Type-Conversion.md#conversion-errors)
must outlive the result and identify the original field even when an array
element converter reassigns the caller’s view. Preserve diagnostics from
custom converters. For platform differences, see [floating-point checks](Testing.md#floating-point-conversion-contract).

## Cancellation and callbacks

| Behavior | Tests |
|---|---|
| Blocking and nonblocking dispatch, abandonment and recovery | [`cancel_handle`](../test/integration/cancel_handle.cpp) |
| On-demand cancellation, rollback and session reuse | [`query_attempt`](../test/integration/query_attempt.cpp), [`cancellation`](../example/cancellation/main.cpp) (example) |
| Reentry, callback replacement and last-owner cleanup | [`recursion_guard`](../test/unit/recursion_guard.cpp) (unit), [`callback_reentrancy`](../test/integration/callback_reentrancy.cpp) |
| Logging exceptions, notice delivery and allocation failure | [`log`](../test/integration/log.cpp), [`notices`](../test/integration/notices.cpp), [`pool_allocation`](../test/integration/pool_allocation.cpp) |
| Listener lifetime, shared handler snapshots and delivery of channel, payload and sender PID | [`notifications`](../test/integration/notifications.cpp) |

**Cancellation.** For `cancel_handle`, use a second session with the same role and
`track_activities = on`. Wait for `PgSleep` in `pg_stat_activity` before
dispatch so cancellation reaches the intended query.

For `query_attempt`, observe the advisory lock wait in `pg_locks` before
dispatch. Leave the synchronous deadline expired and forbid synchronous
polling. Check reuse in autocommit, after nonblocking rollback and through
the parent after rolling back a savepoint. Separately, use `SET LOCAL
statement_timeout` with `pg_sleep` to exercise SQLSTATE `57014` without
client dispatch. Check recovery without asserting elapsed time.

**Checkout lifetime.** Use a one-slot pool and release the caller's
connection reference. Control completion order by advancing one attempt
at a time. While either attempt is pending, verify that another checkout
raises `pool_exhausted`. When the query finishes first, accept either
success or `query_canceled`. Check the backend PID and a fresh result
after both attempts finish. If the query is abandoned instead, verify
that the connection closes immediately and the pool recovers capacity
only when the cancellation attempt releases it.

The runnable example drives both sockets together. Allow the query to
win the race and verify the backend PID and final result in either case.

**Ownership.** A rollback attempted from a send logger must leave the insert
in its original transaction. When the last parent reference belongs to a
child, savepoint release can trigger automatic rollback. When it belongs to
a pipeline, finishing or destroying the pipeline must abandon the transaction
without polling or sending rollback SQL.

A throwing logger must preserve the operation’s outcome. Failed notice capture
must leave the command successful and report the failure through
`take_notice_exception()`. See [callback test techniques](Testing.md#testing-callback-reentrancy).

## Nonblocking I/O and pipelines

| Behavior | Tests |
|---|---|
| Coroutine ownership, nested result extraction before and after suspension, exceptions, socket switching and abandonment | [`task`](../test/unit/task.cpp) (unit), [`task_attempts`](../test/integration/task_attempts.cpp) |
| Consecutive and nested yields, inline polling and transitions between yields and socket waits | [`task`](../test/unit/task.cpp) (unit), [`task_attempts`](../test/integration/task_attempts.cpp) |
| Qt query reuse, SQLSTATE reporting, deadline expiry and parent destruction during a socket wait | [Reuse from completion slots](../test/framework/qt/reuse.cpp), [query failures](../test/framework/qt/failures.cpp) |
| Awaiting stream chunks and terminal results, late SQL errors and abandonment with borrowed or task-owned streams | [`task`](../test/unit/task.cpp) (unit), [`task_attempts`](../test/integration/task_attempts.cpp) |
| Awaiting COPY startup, typed and raw reads, cleanup, completion and recovery | [`task`](../test/unit/task.cpp) (unit), [`task_copy`](../test/integration/task_copy.cpp), [writer backpressure](../test/integration/copy_stream.cpp) |
| Coroutine drivers, [yields around a socket wait](../test/framework/task_queries.hpp), SQL errors, connection reuse, socket changes and timeout cleanup | [GLib, libevent and libuv](../test/framework/task_driver.cpp), [Qt signals and parent destruction](../test/framework/qt_task/task.cpp) ([separate builds](Testing.md#examples-and-excerpts)) |
| Task groups on all four loops, individual and bulk abandonment, destruction during polling or completion, early timer and registration failures, result delivery and exception routing | [Shared task group tests](../test/framework/task_group/main.cpp) ([separate build](Testing.md#callback-task-groups)) |
| GLib task deadlines, socket registration and replacement, watch removal at the next yield and source removal during a yield or wait | [GLib task source](../test/framework/glib_task/turns.hpp) |
| libevent deadlines, socket interest and rearming after an early timeout without polling | [Socket waits](../test/framework/libevent/wait.cpp), [task callbacks](../test/framework/libevent_task/turns.hpp) |
| libuv expiry before and during a poll, initial timer delay, rearming without polling after an early timeout, fixed due time across yields and socket waits, handle cleanup on abandonment | [libuv task callbacks](../test/framework/libuv_task/turns.hpp) |
| Experimental direct task awaits, result delivery, handler associations, strand scheduling across yields and cancellation before the first poll, after a yield, during polling or during a wait | [Asio task tests](../test/framework/asio_task/main.cpp) ([separate build](Testing.md#direct-task-awaits-in-asio)) |
| Pre-existing cancellation with named and temporary tasks owning pending queries, reuse with `throw_if_cancelled(false)` and a subsequent terminal cancellation | [Asio task tests](../test/framework/asio_task/main.cpp) |
| Destroying the task before its caller on strand shutdown with a poll queued or a socket wait outstanding | [Asio task tests](../test/framework/asio_task/main.cpp) |
| Failure after starting zero, one or both socket waits, immediate release of the registration and suppression of late completions | [Asio task tests](../test/framework/asio_task/main.cpp) |
| Cancellation and context shutdown during simultaneous read and write waits under COPY backpressure, then resuming the caller-owned writer | [Boost.Asio and standalone Asio](../test/framework/asio_task/main.cpp) |
| Queued work between COPY batches, exact batch boundaries and late errors | [Asio task tests](../test/framework/asio_task/main.cpp) using the [example batch task](../integration/boost_asio_batch/batch.hpp) |
| External polling, provisional results and one-shot registration | [`nonblocking`](../test/integration/nonblocking.cpp) |
| Bounded groups, rollback on duplicate, later commit and reuse after `finish()` | [`pipeline`](../example/pipeline/main.cpp) (example) |
| A drained pipeline still blocks competing commands and prepared statement management until `finish()` | [`pipeline_mode`](../test/integration/pipeline_mode.cpp) |
| Stream modes, skipped commands, interleaved reads and Sync order | [`pipeline_mode`](../test/integration/pipeline_mode.cpp), [`nonblocking`](../test/integration/nonblocking.cpp) |
| Marker diagnostics and continued execution after an empty query | [`exception`](../test/integration/exception.cpp), [`nonblocking`](../test/integration/nonblocking.cpp) |
| An unexpected marker closes the connection | [`transport_failure`](../test/integration/transport_failure.cpp) |
| [Explicit transaction failure, savepoint recovery and flush without commit](Testing.md#pipeline-recovery) | [`pipeline_mode`](../test/integration/pipeline_mode.cpp) |
| Partial submission and conversion failures with pending responses | [`pipeline_mode`](../test/integration/pipeline_mode.cpp) |
| Conversion temporary lifetimes and rejected parameters before and between successful sends | [`parameter`](../test/integration/parameter.cpp) |
| Late streaming error, rejected mode selection for a skipped command and streaming in the next group | [`pipeline_mode`](../test/integration/pipeline_mode.cpp) |
| Pipeline creation with and without a parent, marker allocation and result ownership after a separator | [`pool_allocation`](../test/integration/pool_allocation.cpp) |
| Descriptor reuse, hangup and deadline expiry without a server | [`multiplexed_poll`](../test/unit/multiplexed_poll.cpp) (unit) |
| Concurrent queries, cancellation and COPY backpressure | [`multiplexed_queries`](../test/integration/multiplexed_queries.cpp), [`multiplexed`](../example/multiplexed/main.cpp) (example) |

**Split responses.** A deferred trigger emits a notice and waits on an
advisory lock held by another session. This separates the result from its
terminator without sleeps. Parsing the terminator with `is_busy()` or
rejecting a competing command must preserve the saved result.

**Pipeline accounting.** Opening a pipeline on a connection must fit the
allocation budget measured when opening one on an existing transaction.
A drained row or chunk stream still blocks pipeline
entry until a regular query clears the mode. Failed marker allocation must
send no sync. Failed result allocation after the separator must leave the
next command and Sync readable.

**Event-loop coverage.** A budget of one result or COPY row forces continuations
regardless of packet boundaries. Fresh `PQsocketPoll()` waits model one-shot
registration. Platform-specific edge-triggered backends remain untested.

Run `ctest --preset dev -R '^multiplexed' -V` for the [shared polling helper](../example/poll.hpp),
example and integration test. Allow four sessions. An observer checks
`pg_locks` and releases advisory locks only after other queries progress.
The loop must never invoke synchronous waits on its connections.

## Transport, deadlines and recovery

| Behavior | Tests |
|---|---|
| Pending output, failed sync, disconnects and COPY flushes | [`transport_failure`](../test/integration/transport_failure.cpp) |
| Interrupted waits, capped intervals, checkout capacity and deadlines for adding idle connections | [`checkout_deadline`](../test/integration/checkout_deadline.cpp) |
| Unlimited start timestamps and effective deadlines for waits and result reads | [`log`](../test/integration/log.cpp), [`deadline`](../test/integration/deadline.cpp) |
| Absolute limits across callbacks, streams, COPY and commit | [`deadline`](../test/integration/deadline.cpp) |
| Buffered results, interrupted commands and abandoned streams | [`recovery`](../test/integration/recovery.cpp) |

**Failure injection.** The [test build](../test/CMakeLists.txt) redirects calls
only in the test’s copies of the sources. Keep each substitution where the
native call occurs so forwarding functions still reach libpq.

- `connection_io.cpp` redirects `PQsendQueryPrepared` to fail COPY submission
  before the transfer acquires exclusive access. Check that the parent
  transaction remains usable if retained and cleanup never blocks if
  the last external owner releases it during submission.
- `connection_io.cpp` also redirects `PQflush`, `PQconsumeInput` and `PQisBusy`.
  Force pending output independently of socket buffer size, or delay the
  separator and fail a read after a real result. Check that the original
  diagnostic and confirmed commit outcome survive.
  For [buffered stream continuation](../test/integration/transport_failure.cpp),
  use native `PQisBusy` and `PQconsumeInput` in the test to leave the next
  chunk ready in libpq. Arm the input failure only then. `poll_next()` must
  return the chunk without triggering the failure, regardless of packet boundaries.
- `cancel_handle.cpp` redirects `PQcancelCreate` and `PQcancelStart`.
  Failed handle creation leaves the pending query usable. Fail dispatch
  before forwarding to libpq, so no request can reach the backend. Check
  that the handle is consumed, the blocked query retains its socket
  interest and the connection remains usable after the lock is released.
- `internal/query_state.cpp` redirects `PQsetChunkedRowsMode`. Fail after
  submission and verify that `stream_start()` invalidates the session while
  manual `set_chunk_mode()` leaves the response readable.
- `pipeline.cpp` redirects `PQenterPipelineMode` and `PQpipelineSync`.
  Failed entry leaves the connection usable. A reported failure after a
  real marker was queued must preserve the diagnostic and close the session.
  [Abandoning an unsynchronized pipeline](Testing.md#pipeline-recovery)
  must close the connection without calling `PQpipelineSync`, even when
  all responses have been read.
- `connection_attempt.cpp` redirects `poll_connect` for checkout only.
  A longer timeout set by the initializer must not extend checkout.

**Deadlines.** Hold an advisory lock in another session or wait until the
deadline inside conversion or logging. Check outcomes before and after
confirmation without asserting elapsed time. Distinguish a buffered result
from an idle session when checking reuse.

## Pool lifecycle

| Behavior | Tests |
|---|---|
| Cross-thread handoff, idle reuse and defaults | [`connection_pool`](../test/integration/connection_pool.cpp) |
| Bounded scheduling, nonblocking checkout and query completion | [`nonblocking_pool`](../example/nonblocking_pool/main.cpp) (example) |
| Nonblocking creation, capacity and abandonment | [`connection_pool_attempt`](../test/integration/connection_pool_attempt.cpp) |
| Reset, initializer overrides and backend reuse | [`session_reset`](../test/integration/session_reset.cpp) |
| Streaming mode and pipeline eligibility | [`pipeline_mode`](../test/integration/pipeline_mode.cpp), [`session_reset`](../test/integration/session_reset.cpp) |
| Callback copy, reservation and reset submission failures | [`pool_allocation`](../test/integration/pool_allocation.cpp) |

**Ownership.** Exercise both checkout paths when dropping the last external
pool owner during callbacks. Check that callback state survives handoff,
borrower overrides are cleared before validation and failed or abandoned
operations release capacity. Disabling libpq nonblocking mode during
initialization must trigger rejection and replacement.

**Bounded scheduling.** Keep more requests than slots in `nonblocking_pool`.
Verify every result, the completion count and the release of all checkouts.
Allow either slot to finish first. Avoid sleeps and assumptions about backend
assignment. Keep the same deadline when refilling a slot.

**Cleanup notifications.** In `connection_pool`, use latches to pause
validation while cleanup holds every idle connection in a full pool.
Check that `connection()`, `connection_start()` and `try_borrow_idle()` report
unavailability without waking the caller. Restoring an idle connection
must wake the scheduler, including after overlapping cleanup passes.
Keep the empty-list check and recording of a missed checkout under the
same lock, including the `try_borrow_idle()` fast path. Check that returns and
additions clear the pending wakeup. A subsequent uncontended pass must
stay silent so a maintenance worker does not keep waking itself.

**Session state.** Default idle checkout sends no SQL. After a drained stream,
`preserve` evicts the session. With `discard_all`, verify the same backend
accepts a pipeline after only `DISCARD ALL`. Reject an initializer that
leaves streaming mode set.

Inject a native `BEGIN` after validation to force reset rejection. Block
the response after `DISCARD ALL` to test timeout, concurrent progress and
abandonment. Change defaults during reset to distinguish captured checkout
settings from initializer overrides and the original pool logger.

## Transactions, retries and prepared statements

| Behavior | Tests |
|---|---|
| Transaction commands, savepoints and rollback with unread results | [`transaction`](../test/integration/transaction.cpp), [`transaction_attempt`](../test/integration/transaction_attempt.cpp) |
| Session defaults, explicit deferrability and transaction settings on each attempt | [`transaction`](../test/integration/transaction.cpp), [`transaction_attempt`](../test/integration/transaction_attempt.cpp), [`retry_transaction`](../test/integration/retry_transaction.cpp) |
| Nonblocking child recovery, parent rollback and restart on the same connection | [`transaction_attempt`](../test/integration/transaction_attempt.cpp) |
| Confirmed commit followed by cleanup failure | [`commit`](../test/integration/commit.cpp), [`transaction_attempt`](../test/integration/transaction_attempt.cpp) |
| [Retry eligibility](Testing.md#testing-transaction-retries), savepoint recovery, fresh snapshots and pool capacity during backoff | [`retry_transaction`](../test/integration/retry_transaction.cpp) |
| [Nonblocking streams](../doc/Event-Loop.md#streaming-a-query), chunk boundaries, recovery after conversion and SQL errors, cancellation, pool return and abandonment | [`query_stream`](../test/integration/query_stream.cpp), [`multiplexed`](../example/multiplexed/main.cpp) (example) |
| Nonblocking statement execution, on-demand cancellation, exclusive access, abandonment and checkout release | [`query_attempt`](../test/integration/query_attempt.cpp), [`transport_failure`](../test/integration/transport_failure.cpp) |
| Preparation, description, deallocation and aliased SQL | [`prepared_attempt`](../test/integration/prepared_attempt.cpp), [`text_input`](../test/integration/text_input.cpp) |
| Allocation failure before query submission, transaction control or preparation | [`pool_allocation`](../test/integration/pool_allocation.cpp) |
| Cursor lifetime, savepoint rollback and nonblocking commands | [`cursor`](../test/integration/cursor.cpp), [`nonblocking`](../test/integration/nonblocking.cpp) |

**Retries.** Commit a competing update between the first read and write to
force a serialization conflict. A deferred constraint trigger tests rejection
at commit. Check that the retry sees a fresh snapshot and that pool release
precedes the retry callback.

An interrupted commit with an unknown outcome must run the work exactly
once and leave no idle pooled connection. If the count is zero after
unwinding, compare the [optimized and unoptimized clang-cl runs](Testing.md#investigating-clang-cl-retry-failures)
before changing retry logic.

**Confirmation.** Hold a substituted response open with an advisory lock
after confirmation, then close the connection or abandon the attempt.
Preserve the confirmed outcome for transactions started from either a
connection or a direct transaction.

**Prepared names.** Reuse SQL that shares storage with an rvalue name after
`prepare_start()` returns but before polling. Both preparation paths copy
the name. For description and deallocation, check that the send callback
receives the original name pointer for both `prepared` and `prepared_literal`.
Replace the identifier after the start call and before polling. With a long
identifier, only the pending operation needs an allocation before submission.

## Diagnostics

| Behavior | Tests |
|---|---|
| SQLSTATE dispatch, fallback errors and source locations | [`sqlstate`](../test/unit/sqlstate.cpp) (unit) |
| Origins of query, COPY and nested commit failures | [`exception`](../test/integration/exception.cpp), [`sql_diagnostics`](../test/integration/sql_diagnostics.cpp), [`commit`](../test/integration/commit.cpp) |
| Late errors during streaming, COPY and pipeline synchronization | [`sql_diagnostics`](../test/integration/sql_diagnostics.cpp) |
| Deferred unique violation after a short `RETURNING` chunk | [`sql_diagnostics`](../test/integration/sql_diagnostics.cpp), [`query_stream`](../test/integration/query_stream.cpp) |

Use deferred constraints or triggers to fail after an initial success.
Substituting an extra result for the final null after a late error must
close the connection.

## COPY

| Behavior | Tests |
|---|---|
| Text decoding, malformed tags and overflowing row counts | [`copy_parser`](../test/unit/copy_parser.cpp) (unit) |
| Empty queries, connection reuse and direction mismatches at startup | [`exception`](../test/integration/exception.cpp), [`copy_stream`](../test/integration/copy_stream.cpp) |
| Typed widths, raw binary data, flush boundaries and row counts | [`table_writer`](../test/integration/table_writer.cpp) |
| Writer state checks before raw input validation and typed row checks before conversion | [`table_writer`](../test/integration/table_writer.cpp), [`copy_stream`](../test/integration/copy_stream.cpp) |
| Flush retries, single end-marker submission across pending commit and abort, and transport failure | [`transport_failure`](../test/integration/transport_failure.cpp) |
| Borrowed views, pending writes, move and abandonment | [`copy_stream`](../test/integration/copy_stream.cpp) |
| Cancellation, abort and transaction recovery | [`copy_stream`](../test/integration/copy_stream.cpp) |
| Nested conversions, NULL and recovery after exceptions | [`table_reader`](../test/integration/table_reader.cpp), [`copy_stream`](../test/integration/copy_stream.cpp) |
| Savepoint recovery and reuse of the parent | [`table_reader`](../test/integration/table_reader.cpp), [`table_writer`](../test/integration/table_writer.cpp), [`copy_stream`](../test/integration/copy_stream.cpp) |
| Filtered counts and deferred failure at transaction commit | [`table_writer`](../test/integration/table_writer.cpp), [`copy_stream`](../test/integration/copy_stream.cpp) |
| Explicit drain, late errors, data-modifying readers and expiry | [`table_reader`](../test/integration/table_reader.cpp), [`copy_stream`](../test/integration/copy_stream.cpp), [`deadline`](../test/integration/deadline.cpp) |
| Reentry, final command tags and automatic cleanup | [`table_reader`](../test/integration/table_reader.cpp), [`table_writer`](../test/integration/table_writer.cpp), [`log`](../test/integration/log.cpp) |

**Writer input.** Use the [conversion probe](../test/utils/parameter_types.hpp)
to verify rejection before conversion. Pass a null character pointer to
`insert_raw()` on ready and finished writers. Check the exact exception type
because `std::invalid_argument` derives from `std::logic_error`.

**Cancellation.** Both writer APIs must propagate a trigger's `57014` as
`query_canceled` during commit and accept it during abort. Also test cancellation
of a blocked insert. Observe the advisory lock wait in `pg_locks` before
dispatch and its disappearance before abort. Keep the blocking session’s
lock held throughout. Check rollback and connection reuse.

**Backpressure.** Check [pending reads and raw input ownership](Testing.md#testing-copy-transfers).
Move a pending drain before cancellation and separately resume one to successful completion.
Force a pending flush between raw writes. A split escape
sequence must survive the boundary and retrying a blocked flush must
preserve the row. A transport failure makes the writer unusable.

**Completion.** A successful `DELETE` substituted for the final COPY response
must be rejected on the final read, drain and cancellation. Only destructor
cleanup should log the suppressed error. Check connection reuse after abort, cancellation and late errors. See [parser invariants](Testing.md#testing-the-text-copy-parser)
for buffer lifetimes and partial writes on failure.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
