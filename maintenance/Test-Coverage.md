# Test coverage

[Maintenance](README.md) · [Contributing](../CONTRIBUTING.md)

Use [Build and test](../doc/Development.md#build-and-test) to configure the database and select a test. These notes describe the purpose and setup of specific tests.

- **Conversion** · [Allocation and binding](#allocation-and-binding) · [Result conversions](#result-conversions) · [COPY](#copy)
- **Execution** · [Transactions and retries](#transactions-retries-and-prepared-statements) · [Pool lifecycle](#pool-lifecycle) · [Nonblocking I/O](#nonblocking-io-and-pipelines)
- **Failure paths** · [Cancellation and callbacks](#cancellation-and-callbacks) · [Transport and recovery](#transport-deadlines-and-recovery) · [Diagnostics](#diagnostics)

## Allocation and binding

The `pool_allocation` integration test injects allocation failures while opening, returning and inspecting real pooled connections. It uses the same dedicated database as the other integration tests.
It checks that failed additions and copy assignments preserve existing connection parameters and that failed structured connection attempts release pool reservations.
For `execute()` with a SQL literal and an integer parameter, it blocks allocation until the send callback, starting after checkout for the pool overload.
It checks that the connection remains reusable if result allocation fails after the response has been consumed.
It also fails allocations during construction of explicit `direct()` handles, top-level transactions and savepoints up to the send callback. A failed allocation must send no SQL and leave the connection idle or the parent transaction usable.
It fails successive notice capture allocations and checks that the command succeeds and `take_notice_exception()` reports the failure.
For dynamic parameters it fails successive allocations in copy assignment, `bind()`, `bind_range()`, `reset()` and `bind_placeholders()` and executes the original bindings after each failure.
It checks that lists remain reusable after allocation failures during unsized range traversal, repeated self-binding and placeholder formatting.
It also checks that allocation failures during `as_array()` and subsequent binding preserve the original list.
It bounds the number of allocations when appending one existing binding at a time to detect repeated array reconstruction.
It compares the allocation count for a sized range with one equivalent variadic bind. Each attempt and the reference bind start with a fresh list containing `42` so both measurements exclude setup and start with the same capacity.
It blocks the next allocation while appending empty lists and ranges.
It blocks allocations up to the send callback for a single list, two empty lists and multiple lists with up to 16 positions.
At 17 positions, it fails the buffer allocation, checks that the connection and bindings are reusable, then allows one allocation for the combined arrays.
Mixed calls with an integer allow one more allocation for the captured value on both paths.
It also blocks allocation during a successful integer conversion to detect eager copying of a long column name for diagnostics.
The [`parameter_type` unit test](Implementation-Notes.md#fixed-width-parameter-expansion) checks range constraints, capacity checks before and during traversal, single-pass consumption and rollback after iterator failure.
The `placeholder` unit test checks compile-time constraints, numbering and range limits. The `parameter` integration test executes generated SQL with repeated positions, multi-row inserts, optional multi-column values and aliased lists.
The `parameter_type` and `parameter` tests exercise a custom conversion that can return an integer or throw. They check that failed conversions preserve earlier bindings.
The `parameter_traits_array` test checks that a disengaged `std::optional< std::vector< oid > >` retains its array type and encodes SQL NULL in query parameters, array elements and COPY fields.
The `parameter` test checks that a list passed with `std::move` remains usable during checkout and after execution. It also executes a copy saved by a logging callback.
A prepared pipeline submission combines a repeated list with a binary conversion temporary. The test checks that the ordinary argument was captured before the temporary expired and that the list can be reset before reading the result.
An oversized argument pack must fail before invoking a throwing conversion.
The `parameter_traits` test checks the pointers and byte counts returned by text parameter validation, including a substring, a partially used buffer, an empty view and a null pointer.
It also checks that the traits for `binary_parameter` borrow the input, reject implicit conversions and exclude array and typed COPY serialization.
The `prepared` integration test checks all 256 byte values, dynamic snapshots and the distinction between empty and NULL.
It also checks that changing and destroying the input after a direct `send()` leaves the pipelined value intact.
The `log` test checks hexadecimal text and binary byte counts for ordinary and prepared statements.

Run `text_input` with [the test database configured](../doc/Development.md#build-and-test) and the libpq you intend to deploy.
Configure with `cmake --preset dev -DTAOPQ_USE_EXPLICIT_TEXT_LENGTHS=ON`, build with `cmake --build --preset dev` and run `ctest --preset dev -R '^text_input$'`. Repeat with `OFF` for the default path.
The test checks formats and lengths in both send callbacks for strings, formatted scalars, hexadecimal bytea, chrono values, direct arrays and `as_array()`.
It also checks an optional value in the same call and the fallback for a call containing an empty dynamic parameter list. It binds the first four bytes of `12345` as an integer and expects `1234` for ordinary and prepared queries.
This detects both a scan to the terminator and binary interpretation of the text.

## Result conversions

The [result traits unit test](../test/unit/result_traits.cpp) checks [conversion diagnostics](../doc/Result-Type-Conversion.md#conversion-errors), including numeric failure reasons, array positions and truncated value previews.
The [floating-point unit test](../test/unit/floating_point.cpp) checks parsing and rounding near the smallest normal and subnormal values.
The [result integration test](../test/integration/result.cpp) checks structured field positions in aggregates, slices and COPY rows, the original source location and preservation of diagnostics supplied by custom converters.
It also checks that diagnostics outlive the result and still identify the original field when an array element converter reassigns the caller's row view.

## Cancellation and callbacks

The [logging test](../test/integration/log.cpp) runs the same operation with and without a logger, then makes the operation throw.
It checks that exceptions from logging callbacks do not interrupt the operation and that a failed operation propagates its exception without invoking the result callback.

The `cancel_handle` test uses a second connection with the same role to observe the target backend in `pg_stat_activity`.
It exercises blocking and nonblocking dispatch, including checkout retention, abandonment and transaction and pipeline recovery.
It waits for the `PgSleep` wait event before dispatching cancellation and requires the server's default `track_activities = on` setting.

The `callback_reentrancy` test attempts rollback from a send logger and checks that the insert stays in its original transaction.
During a connection-level `execute()`, the polling callback checks that recursive `execute()` and `describe_start()` calls on the same connection throw `std::logic_error`.
It exercises polling callback replacement, parameter conversion, cross-connection operations and pipeline synchronization through both the pipeline and the connection.
It keeps a local transaction owner while parameter conversion resets another pointer and checks automatic rollback after `send()` and result retrieval.
When a child owns the last reference to its parent transaction, the test checks automatic rollback after savepoint release.
When a pipeline owns that reference, both `finish()` and destruction must abandon the transaction without polling or sending rollback SQL.

## Nonblocking I/O and pipelines

The `nonblocking` test fails if the connection polling callback runs during externally driven retrieval.
A deferred trigger flushes a notice and waits on an advisory lock held by another test session.
This separates the initial result from the end of its response without sleeps. One case calls `pg_terminate_backend()` on its own blocked test session to verify disconnect handling.
The test calls `is_busy()` to parse the end of a response before retrieving the saved result and verifies that competing commands leave it intact.
For explicit transactions it substitutes a native response to force the split, then checks synchronous and nonblocking rollback, savepoint recovery and reuse of the same pooled session.
It also covers streaming, pipelines, COPY rejection, recursive calls during result retrieval and explicit closure.
Its portable event-loop test models one-shot registration with fresh `PQsocketPoll()` waits and a deadline per operation. It covers large results, single rows, chunks, pipelines and COPY.
A budget of one result or COPY row forces continuations independently of packet boundaries. The test checks registration cleanup on success and SQL failure. It does not exercise a platform-specific edge-triggered backend.
The `pipeline_mode` and `nonblocking` tests check that a completed single-row or chunked stream prevents pipeline entry until a regular query clears the mode. They verify that the first pipelined query then returns all rows in one result.
They also check pipeline ownership, premature sync consumption, consecutive markers, streaming, skipped commands and interleaved blocking and nonblocking reads.
The `pool_allocation` test fails marker allocation with another synchronization point already queued. It verifies that no native sync was attempted and that both groups can still be completed in order.
It also fails allocation of the shared result control block after a response separator and checks that the next command and Sync are still readable.

The [multiplexed example](../example/multiplexed/main.cpp) and the `multiplexed_queries` integration test share a [multi-socket polling helper](../example/multiplexed/poll.hpp).
Run all three related targets with `ctest --preset dev -R '^multiplexed' -V`.
The `multiplexed_poll` unit test uses simulated registrations to check changing descriptors and events, hangup delivery, descriptor reuse and deadline expiry without a server.
The integration test uses up to four sessions, including a synchronous observer that holds advisory locks and checks `pg_locks`. It forbids synchronous waits on the connections driven by the loop.
It drives pool checkout, cancellation dispatch and unrelated queries while a query is blocked. It expires a waiting operation between streamed rows and checks that a peer continues after another backend is terminated.
A large COPY insertion exercises backpressure alongside a chunked query and a short query. The test releases the locks only after the short query completes and the stream makes progress.
It checks transaction recovery, connection reuse and pool capacity without sleep-based timing assertions.

## Transport, deadlines and recovery

The `transport_failure` test terminates its own idle and busy test backends using another connection with the same role.
For deterministic failures, this test target compiles its own copies of `connection_io.cpp` and `pipeline.cpp`.
The [test build](../test/CMakeLists.txt) redirects `PQflush`, `PQconsumeInput` and `PQisBusy` in the first file and `PQpipelineSync` in the second.
The library and the test's forwarding functions call libpq directly. Keep each redirection on the source file that makes the native call.
The test simulates pending output to check `try_flush()` and the native log status independently of socket buffer sizes.
It also forces a pending or failed flush during synchronous COPY after several raw insertions. It checks that the writer waits before sending more data, preserves the row across retries and becomes unusable after a transport failure.
It reports a failed sync after libpq has queued a real marker and checks that taoPQ closes the session.
The test can delay the response separator after receiving a real PostgreSQL result, then fail the next read. It checks diagnostic lifetime, typed server errors, commit outcomes, logging order, attempt cleanup and pool capacity.

The [checkout deadline test](../test/integration/checkout_deadline.cpp) drives timed establishment against PostgreSQL. Only its copy of `connection_attempt.cpp` redirects `poll_connect` to inject interrupted waits, capped intervals and timeouts.
It checks deadline retention, reset, immediate exhaustion and capacity recovery. It verifies that a longer operation timeout set by the initializer reaches the borrower without extending the checkout deadline.
The initializer and borrow logger can wait until the supplied limit to check expiry after callbacks.

The [deadline test](../test/integration/deadline.cpp) checks absolute limits across submissions, transaction control, streaming, COPY and pool reuse.
A second session holds an advisory lock while a blocking read expires. The test waits until the configured deadline during conversion and send logging, with no assertion on elapsed time. It injects polling timeouts before and after commit confirmation and verifies nonblocking operations with an expired deadline.

The `recovery` test interrupts synchronous queries and prepared statement operations, resumes asynchronous reads and checks direct transaction ownership.
It also distinguishes buffered results from idle sessions and checks transaction and pipeline states before and after recovery.
It covers abandoned row and chunk streams, pool eviction, manual pipelines and the order of invalidation relative to exception propagation.

## Pool lifecycle

The `connection_pool` test transfers a checkout to a worker and back while a second checkout executes independently.
It also releases the last external pool owner during creation, validation, discard and maintenance notifications and checks lifetime through failure logging.
The `connection_pool_attempt` test covers nonblocking creation, idle reuse, capacity limits, callback lifetimes, configuration changes, failures and abandonment. It checks return on move assignment and releases the last external pool owner during failure logging.
The `pool_allocation` test fails the copy of the polling callback before idle selection in both checkout paths.
The `connection_pool` and `connection_pool_attempt` tests check that initializer changes to client settings reach the borrower. The synchronous test also checks that reuse and checkout after `add_connection()` apply fresh defaults.
The `connection_pool` and `connection_pool_attempt` tests disable libpq's nonblocking mode during initialization and checkout. They verify rejection, capacity recovery and replacement. The synchronous test also verifies reuse after the borrower restores nonblocking mode.
The `session_reset` integration test checks that default idle checkout sends no SQL and that opt-in reset reuses the backend while removing session state and restoring the initializer.
After a drained single-row or chunked stream, `pipeline_mode` checks eviction under `preserve`.
Under `discard_all`, `session_reset` checks that the same backend survives idle cleanup and accepts a pipeline immediately after synchronous or nonblocking checkout.
It verifies that only `DISCARD ALL` is sent between the stream and the pipeline and that the pool rejects a reset initializer that leaves streaming mode set.
It injects a native `BEGIN` after validation to force reset rejection and substitutes a blocked response after `DISCARD ALL` to test timeout, abandonment, callback lifetime and concurrent progress.
It changes pool defaults during reset and checks that the initializer sees the captured settings, the borrower receives the initializer's overrides and the original pool logger observes the borrow.
It checks that the pool clears all three overrides before validating the returned connection.
For synchronous and nonblocking creation and reset, it counts polling callback copies and checks that mutable state carries over from initialization to the borrower.
It checks that recursive access from the initializer or a reset logger fails and that abandoning a pending reset between polls releases the slot.
One case uses a second connection to terminate its own blocked test backend. The `pool_allocation` test injects failure during synchronous and nonblocking reset submission.

## Transactions, retries and prepared statements

The `retry_transaction` test creates a serialization conflict by committing a competing update between the first read and write.
It checks that the next attempt sees a fresh snapshot and uses a deferred constraint trigger to reject a commit.
It also injects rollback and commit cleanup failures, verifies pool release before retry callbacks and checks callable constraints at compile time.
It keeps a finished child across a retry to check that the child releases its managed parent.
The timed cases exercise a retry inside a pool initializer, deadline restoration, and expiry during pool return and backoff. They inspect nested SQL diagnostics and wait until the deadline at the final response separator to check confirmed commit and attempt exhaustion.

For failures that must not trigger a retry, `check_once()` logs the expected exception and call site, then reports the attempt count and connection and transaction states.
An unexpected retry reports the attempt number and SQLSTATE.
When `on_retry` deliberately throws `deadlock_detected`, the [retry test](../test/integration/retry_transaction.cpp) prints the callback's attempt number and the original SQLSTATE.
It reports the work function's attempt count and both states inside the callback and again after catching the exception.

For retry limits, interruptions and deadline failures, `check_count()` prints the call site and the actual and expected counts separately from the state assertions.
After an interrupted pooled operation, compare the work count with the pool's idle, borrowed, creating and processing counts.
The `interrupted commits` counter records calls to the work function before it installs the throwing poll callback.
The work must run exactly once even though the commit outcome is unknown, and the test pool must have no idle connection.
Both [Windows clang-cl builds](Testing.md#checking-toolchain-versions) check the same local counter after unwinding to detect lost callback writes.

The `prepared_attempt` test drives preparation, description and deallocation with an external socket wait. It checks SQL errors, exclusive access, callback lifetimes, pool return and abandonment.
For synchronous and nonblocking description and deallocation, the send callbacks verify that the name points directly into the prepared literal.
The `prepared_attempt` and `text_input` tests reuse SQL that shares storage with the name after `prepare_start()` returns and before polling.
The [text input test](../test/integration/text_input.cpp) also checks the SQL stored by PostgreSQL when `prepare()` receives an rvalue name and the SQL uses the same string or a pointer into it.
Both operations copy the name. The [`prepared` constructor](../include/tao/pq/prepared.hpp) can move from a non-const rvalue string only after validating it.
The `prepared_attempt` test substitutes a blocked query for the end of a response and moves the pending attempt. It then releases an advisory lock or terminates its own blocked backend to check recovery.
The `pool_allocation` test fails allocations before submission of all three prepared statement operations inside a transaction.
It also blocks allocation up to the send callback for synchronous `describe()` and `deallocate()` with an owning identifier or a literal. For `describe_start()` and `deallocate_start()` with a literal, it allows one allocation for the pending operation.

The `transaction_attempt` test drives transaction control with an external socket wait. It checks savepoint release failure, rollback with unread results, ownership, abandonment and commit outcome reporting. It also checks destruction with mixed synchronous and nonblocking parents and children, logging during unwinding and pool eviction.
It exercises the event-loop example's deadline helpers with already expired deadlines, including a locally ready attempt, submission and recovery, optional deallocation, and expiry before and after commit confirmation. The `copy_stream` test checks expiry between reader batches. These tests use no sleeps or timing thresholds.
A second session holds an advisory lock to keep a substituted response pending after commit confirmation. The test then closes the connection or abandons the attempt.
The `pool_allocation` test also checks allocation failures before nonblocking start, savepoint creation, rollback and commit.

The `cursor` test exercises [PostgreSQL cursors](../doc/Transaction.md#postgresql-cursors) with bound parameters, interleaved queries, early close, transaction cleanup, savepoint rollback and `WITH HOLD`.
The `nonblocking` test also drives cursor commands through `send()` and `try_get_result()` with blocking waits disabled.

The `transaction` test compares the SQL for top-level transactions started from a connection and from a direct transaction.
It injects polling failures and alters libpq responses to check that failed transaction commands close the connection.
The `commit` and `transaction_attempt` tests check that both ways of starting a transaction preserve confirmed commit outcomes through cleanup failures.

## Diagnostics

The `sqlstate` test checks C++ source locations for manually constructed exceptions, SQLSTATE dispatch and fallback errors.
The `exception`, `sql_diagnostics` and `commit` tests check the reported origins of query, COPY and nested commit failures.

The `sql_diagnostics` test checks late errors from deferred constraints and triggers across autocommit statements, streaming, COPY and pipeline synchronization.
It also substitutes an extra result for the terminating null after a late error and checks that taoPQ closes the connection.

## COPY

The `table_writer` test checks COPY startup for both directions, typed column counts, raw binary round trips and the final row count.
It counts accepted payload bytes between completed flushes across typed and raw writes, including a split escape sequence.

The `table_writer` and `text_input` tests use a shared [conversion probe](../test/utils/parameter_types.hpp) to check that invalid SQL text, blocked COPY operations and invalid column counts are rejected before parameter conversion.
A valid COPY row exercises the same probe and checks the value stored by PostgreSQL.

The [`copy_stream` integration test](../test/integration/copy_stream.cpp) rejects synchronous waits and uses advisory locks on a second session to force backpressure during a large write, cancellation during a read and a delayed final response.
It checks that moves preserve borrowed reader views and pending writer data and that overwriting an unfinished handle abandons its transfer.
It checks that failed parameter conversion during synchronous and nonblocking COPY startup restores the current savepoint for both readers and writers.
For both writer APIs it checks abort after a trigger raises SQLSTATE `57014` and after a cancellation handle interrupts a blocked insert.
It observes the advisory lock wait in `pg_locks` before dispatch and waits for it to disappear before aborting. The blocking session holds the lock throughout.
The test checks the logged result, rollback and connection reuse. It also checks automatic synchronous abort and propagation of invalid input during nonblocking abort.
It round-trips raw COPY data across writes that split fields and rows.
When discarding raw chunks in batches, it verifies connection reuse after successful completion and after a late division-by-zero error.
It terminates its own blocked test backend in one case to verify connection loss during completion.

Both `copy_stream` and `table_reader` exercise nested field conversions, SQL NULL and recovery after a custom conversion throws.
The `table_reader` test also checks that recursive reads fail throughout container collection, including during element conversion.
The `table_writer` test checks that a nested `insert_raw()` during conversion throws `std::logic_error`, that the outer insert propagates it and that the writer remains usable.

The `copy_parser` unit test covers COPY command tags, including malformed and overflowing counts.
The `table_writer` and `table_reader` tests substitute a successful `DELETE` response for the final COPY result.
They check rejection on commit, abort, read completion, cancellation and automatic draining, including cleanup logging and connection reuse.
The `log` test checks that explicit abort propagates a timeout and that automatic abort reports failures through the cleanup callback.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
