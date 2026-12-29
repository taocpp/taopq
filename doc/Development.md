# Development

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

[Build and test](#build-and-test) · [Check documentation](#checking-documentation) · [Format changes](#formatting) · [Review a release](#release-review-roadmap) · [Release checklist](#release-checklist)

Install the [build requirements](Requirements.md), including the development files for libpq 17 or newer.
CTest comes with CMake. The presets use CMake's default generator, typically Unix Makefiles on macOS and Linux or Visual Studio on Windows.
To opt into Ninja, set `CMAKE_GENERATOR=Ninja` before the first configure.
With [GCC on macOS](Installation.md#gcc-on-macos), add `-DCMAKE_VISIBILITY_INLINES_HIDDEN=ON` to the configure step. Use separate configure, build and test commands to pass this option.
If you have several PostgreSQL installations, [select libpq](Installation.md#selecting-libpq) with `cmake --fresh --preset dev -DTAOPQ_PG_CONFIG=/path/to/pg_config` before running the workflow.

## Build and test

> [!WARNING]
> Set `TAOPQ_TEST_DATABASE` to a libpq connection string or URI for a dedicated PostgreSQL database. Integration tests create and drop tables.

If the variable is missing, empty or contains only whitespace, integration tests fail before connecting.
Unit tests do not require a database.
With a local server and a role allowed to create databases, run the following from the repository root.

```sh
createdb taopq_test
export TAOPQ_TEST_DATABASE='dbname=taopq_test'
cmake --workflow --preset dev
```

The workflow configures a Debug build in `build/dev`, builds with strict warnings treated as errors, and runs CTest.
The build and test presets run up to four jobs in parallel by default. To select a job count based on the available CPUs, pass `--parallel` to the individual build and test commands. On systems with `nproc`, for example, use the following commands.

```sh
cmake --preset dev
cmake --build --preset dev --parallel "$(nproc)"
ctest --preset dev --parallel "$(nproc)"
```

To select specific tests, use CTest's filters.

```sh
ctest --preset dev -L unit
ctest --preset dev -L integration
ctest --preset dev -L example -V
ctest --preset dev -R '^transaction$'
ctest --preset dev --rerun-failed
```

With `TAOPQ_BUILD_EXAMPLES=ON` (the default), the integration suite includes the `get_version`, [`tutorial`](../example/tutorial/main.cpp), [`aggregate_readers`](../example/aggregate_readers/main.cpp), [`aggregate_users`](../example/aggregate_users/main.cpp), [`listen_notify`](../example/listen_notify/main.cpp), [`event_loop`](../example/event_loop/main.cpp), [`nonblocking_copy`](../example/nonblocking_copy/main.cpp) and [`multiplexed`](../example/multiplexed/main.cpp) examples.
The notification, event-loop and COPY examples share a [polling helper](../example/attempt.hpp). The [integration test helper](../test/utils/attempt.hpp) checks the `interest()` return type at compile time and validates the descriptor and requested events before waiting.
CTest requires `TAOPQ_TEST_DATABASE` for these examples too. Use `-V` to see CTest output.
When run directly, each example uses `TAOPQ_TEST_DATABASE` if set to a nonempty connection string or URI.
Otherwise it passes an empty connection string to libpq, which reads its [environment variables](https://www.postgresql.org/docs/17/libpq-envars.html).
For example, set `PGDATABASE=taopq_test` to select a database by name.

With `BUILD_TESTING=ON` (the default), unit tests are always built.
Set `TAOPQ_BUILD_INTEGRATION_TESTS=OFF` to build only unit tests or `BUILD_TESTING=OFF` to disable all tests.
To run the unit tests without a server, use a separate build directory.

```sh
cmake -S . -B build/unit \
   -DTAOPQ_BUILD_INTEGRATION_TESTS=OFF \
   -DTAOPQ_BUILD_EXAMPLES=OFF
cmake --build build/unit --config Debug --parallel 4
ctest --test-dir build/unit -C Debug --parallel 4 \
   --output-on-failure --no-tests=error
```

The `ubsan` preset enables `TAOPQ_TEST_UBSAN` to verify that sanitizer errors terminate the test process.

### Troubleshooting database tests

If many tests fail immediately, read the first error with `ctest --preset dev -L integration -V --stop-on-failure`.
For `missing "=" after "taopq_test_db"`, the value is a bare database name.
Use a connection string in the shell that starts CTest. The example below assumes an existing, dedicated UTF-8 test database.
Keep connection strings out of logs. [Review diagnostics](Error-Handling.md#reporting-errors) before sharing test output.

```sh
export TAOPQ_TEST_DATABASE='dbname=taopq_test_db'
ctest --preset dev --rerun-failed
```

For a database-free check, run `ctest --preset dev -L unit`.
See [test coverage](Test-Coverage.md) for what each group exercises.

### Checking documentation

The [documentation workflow](../.github/workflows/documentation.yml) runs on pushes and pull requests, including documentation-only changes. CTest runs the compiled examples in integration builds.

From the repository root, run the local documentation checks with Python 3.8 or later. No third-party modules are required.

```sh
python3 test/check_docs.py
```

The check validates local links and heading targets, manual navigation, public header coverage and marked C++ excerpts against their source files.
It enforces the [80-column limit](Documentation-Guidelines.md#examples) in fenced code blocks in the README and manual, except for literal output marked with `text`.
Keep the [SQLSTATE index](SQLSTATE.md) aligned with the [dispatch tests](../test/unit/sqlstate.cpp). The check compares both class prefixes and full codes.
Keep a complete example in `example/` and register it in [CMake](../example/CMakeLists.txt).
Use the [shared connection helper](../example/connection_info.hpp) so CTest requires a dedicated database and standalone runs honor libpq defaults.
Place `<!-- source: example/tutorial/main.cpp -->` immediately above a `c++` fence for a contiguous excerpt. Use the same convention for a regression test.
The README and website share their first query with the standalone program in [Installation](Installation.md#run-a-first-query). The README marks the excerpt with `<!-- source: doc/Installation.md -->`.
Build the examples and run `ctest --preset dev -L example -V` with a dedicated database. Run any integration tests referenced by excerpts too.
Review the surrounding prose, overload constraints, defaults, lifetime requirements and failure paths separately. The check does not validate remote links or compare unmarked fragments with source files.

## Contributor resources

- [Documentation and example guidelines](Documentation-Guidelines.md) and [documentation checks](#checking-documentation)
- [Review roadmap](#release-review-roadmap), [compatibility](#compatibility), [versioning](#versioning) and [release checklist](#release-checklist)
- [Formatting](#formatting), [static analysis](#static-analysis) and [public headers](#testing-public-headers)
- [Toolchains](#checking-toolchain-versions), [PostgreSQL versions](#postgresql-version-coverage) and [installation tests](#test-an-installation)
- [Implementation notes](#connection-implementation)

## Connection implementation

The [connection class](../include/tao/pq/connection.hpp) owns the native handle and the protocol state. Its member definitions are grouped by operation.

| Source | Responsibility |
| --- | --- |
| [connection.cpp](../src/lib/pq/connection.cpp) | Construction, configuration, metadata, identifier quoting, callback guards and invalidation |
| [connection_io.cpp](../src/lib/pq/connection_io.cpp) | Query submission, deadlines, polling, transport errors and response boundaries |
| [connection_copy.cpp](../src/lib/pq/connection_copy.cpp) | COPY startup, data transfer and completion |
| [connection_notifications.cpp](../src/lib/pq/connection_notifications.cpp) | Notice handlers, channel subscriptions and notification delivery |
| [pipeline.cpp](../src/lib/pq/pipeline.cpp) | Pipeline factories, manual and managed pipeline mode, flushing and synchronization |
| [prepared_attempt.cpp](../src/lib/pq/prepared_attempt.cpp) | Name validation and synchronous and nonblocking preparation, description and deallocation |
| [transaction.cpp](../src/lib/pq/transaction.cpp) | Transaction factories, cleanup and retry helpers |

Query I/O, COPY and notification delivery use the same [private `connection::receive()` template](../src/lib/pq/internal/connection_receive.hpp).
Each call site needs the definition for its own lambda. Keep `notice_capture` in the named `tao::pq::internal` namespace so all three translation units share one receiver and one active capture per thread.
The guard borrows the pending notice buffer only during the native call and restores the previous receiver before invoking application callbacks.
The [notices test](../test/integration/notices.cpp) checks receiver restoration across a query, COPY and explicit notification delivery on the same connection.

### Protocol access and command eligibility

The [caller keeps objects alive during calls](Callbacks.md#lifetime-during-calls), so a member function can borrow `this` across callbacks.
The connection borrows a pointer to the current transaction, pipeline or COPY guard. Each child retains its parent until it restores the previous owner.
For transaction-level operations, `check_current_transaction()` checks this ordering before calling `check_protocol_access()`.
The latter rejects competing operations during a callback or an exclusive nonblocking operation. The operation itself uses the internal I/O functions to make progress.
Outside callbacks, `close()` remains available during an exclusive operation.

Public [status queries](Session.md#checking-status) report libpq's state. Internally, `effective_transaction_status()` counts a saved provisional result as active even if libpq has processed `ReadyForQuery`.
Use `current_command_state()` for a single decision that also depends on pipeline mode. Recheck after a callback, native operation or return to the event loop.

| Operation | Requirements after access and ownership checks |
| --- | --- |
| Start a database transaction | Idle, outside pipeline mode |
| Create a savepoint or use a large object | In a valid database transaction, outside pipeline mode. Large objects require a database transaction handle. |
| Start COPY | In a valid database transaction or idle with a direct handle, outside pipeline mode. A direct handle can also use a manual `BEGIN`. |
| Manage prepared statements | Outside pipeline mode with no pending response. PostgreSQL handles commands in an aborted transaction. |
| Submit an asynchronous query | No pending response outside pipeline mode. Pipelines allow additional submissions. |
| Enter a new pipeline | No pending response or retained streaming mode. Repeated manual entry into a manual pipeline is allowed. |
| Reuse a pooled connection | Effectively idle with no pipeline bookkeeping or native pipeline. A retained streaming mode is allowed only while a reset is pending. The pool applies its [other reuse checks](Connection-Pool.md#reuse-checks) separately. |

### Exclusive nonblocking operations

After checking eligibility, an operation reserves the protocol through [`internal::exclusive_operation`](../src/lib/pq/internal/exclusive_operation.hpp).
An active reservation owns a shared connection reference, including any pool checkout. `get()` borrows the connection while the reservation is active.

| Operation | Acquisition | Owner retained by the operation |
| --- | --- | --- |
| [Prepared statement](../src/lib/pq/prepared_attempt.cpp) | During construction, before submission | The current transaction or savepoint, if any |
| [Transaction control](../src/lib/pq/transaction.cpp) | During construction, including a direct finish that completes locally on its first poll | The transaction and its parents. A successful start transfers the live transaction to the caller. A finish detaches it. |
| [COPY](../src/lib/pq/nonblocking_copy.cpp) | After successful submission | The COPY guard and its parent. If conversion fails before submission, drop the guard under nonblocking protection without releasing a reservation. |

Transaction and prepared statement attempts own their operation through a `unique_ptr`. The [handle lifetime rules](Event-Loop.md#attempt-lifetime) allow `poll()` to borrow it through callbacks.
Define move operations and destructors where the operation type is complete.
Transaction and prepared statement polls call `guard_poll()` before entering their error handlers so a rejected recursive call leaves the outer poll intact.
The guard retains the connection until it has restored the recursion flag.

Each nonblocking COPY handle owns its operation through a `unique_ptr`. Moving the handle between calls leaves the operation at the same address, so borrowed rows and the writer's view of unsent bytes remain valid.
The caller keeps the handle alive and in place during calls and borrowed conversions. The busy flag guards transfer I/O.
The operation destructor asserts that this flag is clear. Moving the handle alone bypasses the destructor. Parameter serialization and row or field conversion do not set the flag.

When the operation finishes, keep the guard returned by `release()` in scope while dropping the retained owners.
This ends exclusive access immediately and keeps the connection alive with blocking destructor rollback disabled.
Dropping the last owner of a parent transaction can run its destructor here. A consumed handle must release its checkout even if the caller keeps the handle.

Release a synchronized response before propagating a prepared statement or COPY error. For abandonment or an incomplete, unrecoverable response, invalidate the connection before releasing the reservation.
Transaction control first distinguishes an unknown COMMIT outcome from a confirmed outcome with failed cleanup. Its logging and outcome handling stay in the transaction implementation.
The reservation destructor invalidates any still-active connection as a fallback. Each operation remains responsible for releasing its own transaction owners in the correct order.

### Result retrieval and ownership

The [connection I/O implementation](../src/lib/pq/connection_io.cpp) wraps each `PQgetResult()` return value in an [`internal::native_result`](../include/tao/pq/internal/native_result.hpp) inside the `receive()` callback.
This gives the result an exclusive owner before notice delivery can interrupt the read. Logging and diagnostic functions borrow the pointer only for the duration of the call.

| Operation | Contract |
| --- | --- |
| `read_native_result(out, end)` | Read one native result. With a null deadline pointer, `false` means more input is needed and leaves `out` unchanged. On `true`, an empty owner means the response separator was consumed. |
| `complete_response(result, end)` | Read through the separator. A late `PGRES_FATAL_ERROR` can replace `PGRES_COMMAND_OK` or `PGRES_TUPLES_OK`, for example when a deferred constraint fails. On `false`, the caller retains the current result for the next attempt. |
| [`read_query_result(result, end)`](../src/lib/pq/internal/query_state.cpp) | Consume a saved or initial result, or read the first one. Return rows, chunks and Sync markers immediately. For an incomplete nonblocking read, save any provisional result on the connection and return an empty owner. |

Passing a deadline by value to `read_native_result()` or `complete_response()` selects the blocking overload. The latter consumes the provisional owner and returns the final one.
If the connection fails during completion, preserve any server error already received so the caller still gets its SQLSTATE and diagnostics.
Synchronous execution and prepared commands use `require_first_result()` to invalidate the connection if the first read fails or returns a separator. These callers cannot resume the read.

[Transaction control](../src/lib/pq/transaction.cpp) requires a separator immediately after the command result. Blocking commands use `expect_response_end()` and nonblocking attempts check the separator in a separate phase.
Classify a top-level COMMIT before reading its separator. Losing the connection before confirmation can leave the outcome unknown. A cleanup failure after confirmation invalidates the connection and preserves the confirmed outcome.

Update command accounting before constructing a public [`result`](Result.md#copying-moving-and-assigning-results), since allocating the shared owner or translating a server error can throw.
The constructor consumes a nonempty native owner. The last shared owner calls `PQclear()`, even if the connection has already been destroyed.
The [result test](../test/integration/result.cpp) uses libpq events to check native identity and destruction on success and SQL failure.

### Pipeline accounting

Outside a pipeline, public `send()` makes the transaction responsible for the response. In a pipeline, [`pipeline_state`](../src/lib/pq/pipeline.cpp) counts unread commands in the open group and in each group closed by a queued Sync.
The oldest queued group takes precedence over the open group. A row or chunk leaves the count unchanged. A complete command response advances the count before converting the result, even if conversion throws a SQL exception.

* A flush can deliver every command result while the open group still needs a Sync. Allocate the marker before native submission so allocation failure leaves the group available for retry. A failed native Sync invalidates the connection.
* When the oldest group reaches zero, a deferred SQL error can precede its synchronization marker. Only consuming the actual marker removes the group. Consecutive markers can represent empty groups.
* The [pipeline test](../test/integration/pipeline_mode.cpp) exercises queued markers followed by an open group. The [SQL diagnostics test](../test/integration/sql_diagnostics.cpp) checks recovery after a deferred error at Sync.

### Connection pool checkout

Synchronous and nonblocking checkout share [`connection_pool::checkout_state`](../src/lib/pq/connection_pool.cpp).
It keeps the pool alive, snapshots the checkout settings before reserving capacity and owns one reservation.
Check the idle list, enforce the total limit and reserve the slot in one critical section so concurrent checkouts cannot claim the same capacity.
Update the [pool counters](Connection-Pool.md#pool-statistics) under the pool mutex. Run I/O and callbacks outside that lock.

| Phase | Ownership and accounting |
| --- | --- |
| Empty | No candidate selected yet, an idle-only miss, a cancelled reservation or a completed handoff. |
| Creating | One slot in `creating` through initialization and validation. Nonblocking creation owns the native connection attempt while connecting. |
| Resetting | One detached candidate in `processing`. Nonblocking reset also owns the direct transaction and tracks whether output needs flushing. Release the transaction before checking for exclusive ownership. |
| Ready | One connection counted in `borrowed`. Hand it to the caller or let its deleter return it to the pool. |

Use the idle entry's reset marker for both validation and checkout. A fresh idle entry can move straight to ready, including with `discard_all`.
Only a returned entry awaiting `DISCARD ALL` can retain streaming mode during idle storage, cleanup and selection.
The ordinary send clears the mode. Require it to be clear both before and after the initializer.
Apply the [checkout settings](Connection-Pool.md#borrowing-connections) once. Move the polling callback into the connection before reset, initialization or direct handoff so the borrower keeps its state and any initializer overrides.
Keep the pool logger snapshot and checkout deadline independent of the connection settings. The initializer can replace the connection logger and shorten its own deadline.
Attachment commits the reservation and moves the candidate into the ready phase before notifications and logging. Keep phase changes nonthrowing. Expiry during handoff follows the usual return path.

On failure, call `fail()` while handling the exception so the logger can inspect it. Destruction cancels any remaining creation or reset as abandoned.
Both paths close detached resources and release the reservation before notifying observers. A cancelled request is empty, so its destructor cannot report abandonment again.
During `poll()`, move the checkout state out of the handle so recursive `poll()` and `interest()` calls see an inactive handle.
Restore ownership only for a pending checkout. On either terminal outcome the local owner releases the pool before control returns to the caller.

### Keeping application conversions out of library code

The compiled library cannot see specializations declared only in application code.
Instantiating the same traits in the library can make the program ill-formed without a diagnostic, even when only a template constraint needs the traits.
[`rows_affected()`](../src/lib/pq/result.cpp) parses the command count with `internal::from_chars` and translates conversion failures at the call site.
[`notify()`](../src/lib/pq/connection_notifications.cpp) binds an internal text type through the normal execution path.

The [compile-only test](../test/trait_instantiation.cpp) builds both implementations with incomplete specializations of `result_traits<std::size_t>` and `parameter_traits<std::string_view>`.
Build `taopq_test_trait_instantiation` with explicit text lengths both enabled and disabled when changing these paths.

## Row and field views

[`field`](../include/tao/pq/row.hpp) and [`table_field`](../include/tao/pq/table_row.hpp) store a row view by value and a column index relative to that view.
This preserves the slice bounds even after the original view is reassigned or destroyed. The underlying result or COPY buffer remains borrowed.
Define each row before its field, then define the inline accessors that construct fields after both types are complete.

Use [`internal::check_column()` and `internal::check_slice()`](../include/tao/pq/internal/check_columns.hpp) before adding the slice offset or checking for a current COPY row.
Check the offset before subtracting it from the available width to avoid unsigned overflow. Keep the zero-width slice check first.

[`internal::convert_field<T>()`](../include/tao/pq/result_traits.hpp) reads nullable text for traits with `null()`. Otherwise it calls the source's `get()` to preserve the source-specific NULL diagnostic.
For non-null text, use [`internal::result_parser::convert<T>()`](#result-conversion-diagnostics). It passes a named `const char*` variable to custom `result_traits<T>::from()` overloads.
The `result_type_direct` concept checks a pointer lvalue. Passing `get()` or `c_str()` directly to a custom `from()` can select a different overload.
For direct conversions, require a callable `null()` to return exactly `T` so fields, array elements and wrappers receive the same type.
Check for a direct `from()` independently of `null()` so an invalid return type cannot silently select a row overload.

`internal::convert_composite<T>()` passes a named const slice to `result_traits<T>::from()` so overload resolution matches `result_type_for` for both row types.
The [aggregate integration test](../test/integration/aggregate.cpp) covers deleted and competing overloads for query and COPY rows.

Check the component types before using [`internal::composite_result_size`](../include/tao/pq/result_traits.hpp) for both the specialization constraint and its `size` member.
Each component consumes at least one column, so zero signals an empty or overflowing total. A representable total also guarantees that every column offset fits.
The [result type test](../test/unit/result_type.cpp) uses custom widths near `SIZE_MAX` to check that overflow cannot make a composite eligible for single-field conversion.

For `pair()`, `tuple()` and multi-argument `iter()`, check `internal::result_element` before checking the complete pair or tuple for the source row.
This accepts const value elements and rejects invalid arguments such as `void` before instantiating the standard library wrapper.
Keep the element constraints on the deleted rvalue overloads of `pair()` and `tuple()` in sync so borrowed values still require a named result.
Single-type iteration converts directly to `T`, which can be immovable.

### Result conversion diagnostics

Keep the [original field and array positions](Result-Type-Conversion.md#diagnostic-fields) until the public exception is ready.
[`convert_field<T>()`](../include/tao/pq/result_traits.hpp) takes the lightweight row view by value. A custom array element converter can reassign the caller's view before a later element fails.
The copy preserves the original row and slice offset. It still borrows the result or COPY buffer.

Use `internal::result_parser::convert<T>()` for nested direct conversions in fields, wrappers and [array elements](../include/tao/pq/result_traits_array.hpp).
For direct traits that inherit `internal::builtin_result<T>`, the dispatcher calls the private `parse()` function.
The base provides the public `from()` entry point. Declare `self_contained` separately according to what the returned value borrows.
The [array parser](../include/tao/pq/result_traits_array.hpp) checks `uses_builtin_result` before moving text directly into `std::optional<std::string>` so it still calls a [custom specialization](../test/integration/traits.cpp).

Built-in parsers throw [`internal::conversion_failure`](../include/tao/pq/internal/conversion.hpp) at the failure site.
Each array level appends the input index as the exception unwinds. `convert_field<T>()` adds the full column index and, for query results, the row index and column name.
[`conversion_failure::raise()`](../src/lib/pq/result_traits.cpp) restores the outermost-first index order and throws `conversion_error` with the original source location.
Calling the public `from()` directly completes this process without any surrounding field information.

Catch only the internal failure when adding positions. A [custom conversion](Result-Type-Conversion.md#errors-in-custom-conversions) can throw its own `conversion_error` or call a public `from()`.
The [result integration test](../test/integration/result.cpp) checks that those exceptions propagate unchanged.

## Collecting rows into containers

[`result`](../include/tao/pq/result.hpp) and [`table_reader`](../include/tao/pq/table_reader.hpp) each implement `as_container<C>()`. Their `vector()` and `map()` shortcuts delegate to it.
[`internal::result_container`](../include/tao/pq/result_traits.hpp) checks construction, conversion of `C::value_type` from the appropriate row type and the insertion operation used by `internal::collect_row()`.
Both paths validate the column count before collecting any rows, even for empty input.

Keep the return types of `vector()` and `map()` explicit so a `requires` expression can check the declaration without instantiating the collection loop.
Row collection and [array decoding](../include/tao/pq/result_traits_array.hpp) share `internal::transferable_result_element`.
For the [listed standard containers](Result.md#container-conversions) with `std::allocator`, insertion constructs a stored element from `value_type&&`. Check the complete value type, including a map's const key.
Custom containers can consume a prvalue directly, and allocator-aware construction can work for an otherwise immovable element.

Use `push_back()` for `std::vector` and `std::deque` because positional insertion can require assignment even at the end.
Keep `insert()` with an end hint for other containers, including custom containers that also provide `push_back()`.
The [aggregate integration test](../test/integration/aggregate.cpp) exercises both paths. A `requires` expression alone can miss assignment inside the implementation of `insert()`.

Ordinary results reserve space when supported. Keep the deleted rvalue overloads on all three methods so borrowed elements, including map keys and values, require an lvalue result.
COPY consumes the remaining rows and requires self-contained elements because each read can replace the buffer. Keep the reader guard active during container construction, conversion and insertion.

## Fixed-width parameter expansion

[SQL submission](../include/tao/pq/internal/query_state.hpp) and [typed COPY inserts](../include/tao/pq/internal/copy_writer_buffer.hpp) use the same C++23 expansion mechanism in all language modes.
[`internal::gen`](../include/tao/pq/internal/gen.hpp) maps each output column to an argument and a column within that argument.
For example, a scalar, a two-column pair and another scalar produce argument indices `0, 1, 1, 2` and column indices `0, 0, 1, 0`.

Clang counts each operand of a fold expression against its expression nesting limit.
This affects a single trait with many columns, a tuple with many elements and a call with many separate arguments.
Constraining a template parameter pack directly introduces an implicit fold, so check the pack with a named concept and expand the individual checks into a Boolean initializer list.
Use `internal::column_count()` to sum fixed widths and list initialization to sequence calls that must run in order.
Keep the overflow-safe SQL limit check separate from the sum.

`std::tie()` borrows the temporary traits objects by reference. An owning tuple would require copying or moving traits that can be immovable.
Keep the tuple and any pointers into these objects within the call that constructs the traits.

* SQL collects types, values, lengths and formats in four passes, then validates binary lengths. The traits stay alive through logging and submission to libpq.
* Both COPY writers call `copy_to<I>()` in column order. The writer owns the serialized bytes, so it can finish sending them after the traits have been destroyed.

Keep the [conversion](../include/tao/pq/parameter_traits.hpp) and [aggregate](../include/tao/pq/parameter_traits_aggregate.hpp) adapters immovable.
The underlying traits can borrow a stored conversion result or a bit-field copy. A default copy or move would leave those references pointing into the source adapter.
Assigning a tuple of references can also write through to the caller's inputs.
`self_contained` tells dynamic binding whether it can retain the encoded columns and later destroy the adapter independently of the input.
It gives no guarantee about copying or moving the adapter.

The `to_taopq()` adapter stores the converted value before its traits so the value outlives any borrows by the traits.
Even when the traits own the encoding, destroying the stored value can use an allocator tied to the input.
Construct both members in place. The returned type can be immovable and its traits can be `final`.
Forward static and instance operations separately for each column. An empty optional still needs static metadata, and array OID lookup requires a constant expression.

The [optional adapter](../include/tao/pq/parameter_traits_optional.hpp) returns the engaged or empty optional directly from separate branches.
Keep the [aggregate test](../test/unit/parameter_traits_aggregate.cpp) building with immovable traits on MSVC and the [array integration test](../test/integration/array.cpp) warning-free with optimization on GCC 15 and 16.
The [array adapter](../include/tao/pq/parameter_traits_array.hpp) uses a named concept for constant OIDs. Inlining the requirement into the variable template's lambda makes MSVC 19.44 select `oid::invalid` for typed arrays.

Keep the array and COPY checks local to the operations that use them. Constrain forwarding members too, since checking a call does not generally instantiate its body.
The [shared conformance checks](../test/utils/parameter_traits.hpp) verify that single-column wrappers preserve array and COPY support independently.
The [parameter serialization test](../test/integration/parameter_serialization.cpp) exercises both writers with custom traits.
It also copies and moves dynamic lists and verifies the captured values after the original inputs and source list are destroyed.

The [parameter type test](../test/unit/parameter_type.cpp) instantiates both SQL and both COPY paths with immovable traits.
The `taopq_test_parameter_type` target compiles four expensive cases separately so the build log identifies slow compilations by filename.
They share [fixtures and constraints](../test/unit/parameter_type.hpp) and run under one CTest entry, `parameter_type`.

- The [protocol limit test](../test/unit/parameter_type_limits.cpp) checks argument counts at and beyond PostgreSQL's parameter limit.
- The [wide tuple test](../test/unit/parameter_type_tuple.cpp) checks SQL, dynamic binding and COPY constraints for lvalues and rvalues.
- The [argument pack test](../test/unit/parameter_type_arguments.cpp) passes scalars to direct SQL and both COPY writers, and adds a dynamic list in a second SQL call. It also expands two arguments into 257 columns on every toolchain.
- The [wide binding test](../test/unit/parameter_type_binding.cpp) binds a 257-column value and checks capacity failure and reuse with `bind_range()`.

With MSVC's `cl.exe`, Ninja compiles the wide tuple and argument pack one at a time to limit peak memory use.
CMake versions before 4.2 can assign a compile pool only to a whole target, so they serialize all sources in `taopq_test_parameter_type` on this configuration.
Other targets can still build in parallel.

The tuple and the separate argument pack normally contain 257 elements each. Both use 256 for Clang 18–20 with libstdc++.
Direct SQL and COPY binding call `std::tie()`, so separate arguments also instantiate a tuple of that width.
With libstdc++ 13–16, the affected combinations exceed Clang's default nesting limit in a fold expression when instantiating the 257-element `std::tuple` alone.
Clang 21 raised the default limit from 256 to 2048. To reproduce the old limit on newer Clang versions, compile with `-fbracket-depth=256`.
Remove the workaround once the minimum supported Clang version reaches 21.

The [parameter test](../test/integration/parameter.cpp) checks ordinary and prepared SQL with a nullable pair and embedded binary zeros.
It verifies that a wide binding checks capacity before conversion and preserves the previous values and argument order on retry.
The [COPY stream test](../test/integration/copy_stream.cpp) checks the same mixed-width row with both writers after a conversion failure.

### Single-column parameters that own their text

The [chrono](../include/tao/pq/chrono.hpp), [hexadecimal bytea](../include/tao/pq/parameter_traits.hpp) and [array](../include/tao/pq/parameter_traits_array.hpp) specializations each select the PostgreSQL type OID and borrow their input only during construction.
Chrono validates the value and moves the formatted string into [`internal::owned_text_helper`](../include/tao/pq/internal/parameter_traits_helper.hpp). Arrays build the literal directly in the helper's string using each element's traits.
Byte vectors and spans share `internal::bytea_helper`, which stores the result of `encode_bytea()`. Deriving one public specialization from another could apply a read-only span customization to mutable spans or instantiate `parameter_traits<binary_view>` before callers can specialize it.
If conversion throws, construction fails and the partial string is discarded.

The helper represents one non-NULL text column. `value<0>()` borrows the current string's `c_str()`. Never cache this pointer across copies or moves, since short strings can live inside the traits object.
SQL uses the text directly, `element<0>()` quotes it as an array element and `copy_to<0>()` escapes it as a COPY field.
Bytea overrides both escaping operations to double the leading backslash.
Keep borrowed storage, SQL NULL handling and binary lengths in their respective traits.

With [explicit text lengths](Parameter-Type-Conversion.md#explicit-text-lengths) enabled, [`internal::direct_parameter_traits`](../include/tao/pq/internal/direct_parameter_traits.hpp) adapts top-level arguments when the call contains no dynamic parameter list.
The scalar adapters reuse validation and formatting functions. The numeric formatters return the number of bytes written, excluding the terminator.
For owned text, the adapter reads the size of the traits object's string. The private `owned_text_traits` alias names the exact specialization so a custom trait inheriting from it keeps its own binding behavior.
The adapter for `as_array()` borrows the existing literal through the call.

Pass each scalar's temporary traits object to `internal::serialize_array_element()` by const reference so overload resolution matches `internal::has_element`.
Keep construction and serialization in one full-expression. A separate local declaration can destroy an implicit conversion temporary before `element<0>()` reads it.

The [chrono](../test/unit/parameter_traits_chrono.cpp) and [array](../test/unit/parameter_traits_array.cpp) unit tests check ownership after copying and moving, type metadata and escaping.
The [chrono integration test](../test/integration/chrono_types.cpp) round-trips nullable timestamp arrays and checks that a failed conversion leaves the COPY writer ready for the next row.

### Aggregate member counting

[Aggregate decomposition](../include/tao/pq/internal/aggregate.hpp) uses a structured binding pack when the compiler and language mode support it.
The C++23 fallback must select a structured binding with exactly the number of direct members. Apply the 99-member limit to that count.
For example, `struct record { int id; char label[8]; };` has two members, although brace elision allows nine separate initializers.

Try one empty braced initializer per member first. This keeps the probe independent of array bounds for ordinary value members.
Some members, including mutable references, require a value. In that case, try conversion probes and replace one position at a time with `{}`.
Parenthesized aggregate initialization prevents brace elision and can identify the count directly, including for a single large array between references.
Otherwise, find the full initializer count and measure how many positions each `{}` consumes. A required trailing member can make only one initializer count valid, so failed probes cannot discard all shorter or longer counts.
This last search can increase compilation time for aggregates combining multiple large arrays with required references.

The [aggregate parameter test](../test/unit/parameter_traits_aggregate.cpp) checks member counting, unsupported result types and the 99-member boundary.
The [text input test](../test/integration/text_input.cpp) exercises bounded array members through SQL, dynamic binding and COPY.

### Pair and tuple parameters

The [pair](../include/tao/pq/parameter_traits_pair.hpp) and [tuple](../include/tao/pq/parameter_traits_tuple.hpp) specializations share [`internal::composite_parameter_traits`](../include/tao/pq/internal/composite_parameter_traits.hpp).
Check the combined width in the specialization constraints. Reading `columns` from the composite already instantiates `internal::gen` with the component widths.
Each composite owns a pair or tuple of element traits by value. Keep references in the input type and decay each element type only when selecting its traits.
An element can still borrow input storage. The composite is self-contained only when all its element traits are self-contained, so dynamic binding captures the encoded values if any element borrows.

Construct pairs directly to preserve the converting constructor's exception specification. Some standard libraries give `std::make_from_tuple` a weaker `noexcept` guarantee for pairs.
Use `std::make_from_tuple` for tuples so a single element's traits always receive the element, even if they can also accept the entire tuple.
Standard libraries can construct tuple elements in different orders. Only the [column order](Parameter-Type-Conversion.md#stdtuple-ts-) is guaranteed.
Return the storage directly from `make()` so copy elision supports immovable element traits.

Adding `const` to a mutable `char[N]` changes [which terminators are valid](Parameter-Type-Conversion.md#zero-bytes-in-text).
For lvalue composites, preserve mutable access along paths to those buffers. Other ordinary value members use const references.
The [dynamic binding rules](Parameter-Type-Conversion.md#argument-access-during-dynamic-binding) preserve the qualification of reference members and mutable access to members declared `mutable`.
For registered aggregates, use `internal::composite_parameter_traits` directly so a tuple specialization cannot change the aggregate's eligibility or column mapping.
Check the combined width and require each member's traits to accept the argument supplied by the stored const tuple.
Take buffer references from the original decomposition and read bit-field copies from the tuple stored in the traits.
The [text input test](../test/integration/text_input.cpp) checks these rules through SQL, dynamic binding and COPY.

At each nesting level, `internal::gen` selects an element and the column within it. Forward each operation to that column by reference and derive its exception specification from the selected accessor.
Preserve static `type<I>()` and `format<I>()` independently for each column. A wrapper must not require an instance for metadata that its component supplies statically.
[Empty optionals](Parameter-Type-Conversion.md#composite-parameter-metadata) use static accessors even when they can throw. [Array OID lookup](Parameter-Type-Conversion.md#array-parameter-types) requires a constant expression and never invokes runtime metadata functions.
A one-element tuple forwards `element()` for array serialization. Array elements must still expand to exactly one column, even when wrapped in a tuple.

## Dynamic parameter storage

Each [`parameter`](../include/tao/pq/parameter.hpp) owns its libpq arrays and shares the captured values with copies and combined lists.
Binding and submission borrow [input lists](Statement.md#dynamic-parameters), including during checkout and callbacks.
Only move construction and move assignment consume a list. Check capacity before moving from a larger list so failure preserves both lists.

Check the total width before conversion when it is known. Grow the arrays geometrically for incremental binds.
Roll back an in-place append on any failure, including iterator and placeholder exceptions.
Save the column count and the owner count separately because one binding can supply several columns.
Build replacements separately for `reset()` and explicit self-binding so every occurrence of the destination supplies the original values.
Skip formatting for empty appends. At the PostgreSQL limit even a request for zero placeholders starting at position 65,536 would throw.

For borrowed columns, pass the temporary traits object to `parameter_storage::capture_values()` by const reference.
Keep construction, `fill()` and the byte copy in one full-expression. An implicit conversion temporary can expire after `fill()` while the arrays still hold pointers into it.
The [parameter type test](../test/unit/parameter_type.cpp) checks the lifetime during `value()`. The [parameter test](../test/integration/parameter.cpp) checks the captured bytes after the temporary is destroyed.

## Testing public headers

The unit tests for individual result and COPY headers compile convenience methods in separate translation units.
The field tests also take the addresses of conversion specializations so missing definitions fail at link time.
Use `ctest --preset dev -R '_header$'` to run these tests and the logging header test without PostgreSQL.

With `BUILD_TESTING=ON`, the optional `TAOPQ_TEST_HEADERS` check compiles one generated source file per public header, including `<tao/pq.hpp>` and `<tao/pq/version.hpp>`.
It excludes internal headers. The check runs during the build and is enabled in the Linux GCC 13 compiler job. To run it locally in a separate build directory, use

```sh
cmake --preset dev -B build/headers -DTAOPQ_TEST_HEADERS=ON
cmake --build build/headers \
   --target taopq_test_headers --parallel 4
```

## Floating-point conversion contract

taoPQ uses the same decimal representation for `float`, `double` and `long double` in every locale.
This applies to scalar and dynamic parameters, result conversions, array elements and typed COPY.
Neither the [formatter](Parameter-Type-Conversion.md#floating-point-parameters) nor the [parser](Result-Type-Conversion.md#floating-point-results) changes the application's locale.
The precision and range guarantees assume the default floating-point environment with rounding to nearest.
taoPQ leaves the rounding mode unchanged. Other rounding modes can affect the last digit or whether a very small value rounds to zero.

* Format finite values with general format and `std::numeric_limits<T>::max_digits10` significant digits of precision.
  Use a decimal point, omit grouping and preserve negative zero. Emit `INF`, `-INF` and `NAN` for non-finite values.
* Parse decimal numbers with an optional leading minus and an optional signed decimal exponent.
  Allow `.5`, `1.`, `-1.25` and `1e+2`. Accept `inf`, `infinity` and `nan` case-insensitively with an optional leading minus. Reject NaN payloads.
  Require complete input. Reject whitespace, decimal commas, hexadecimal input and malformed signs.
* Preserve the target type's precision and range. Accept nonzero subnormals and reject overflow or underflow to zero.
  Report invalid results with `tao::pq::conversion_error`. Never truncate formatted text.

### Testing formatting and parsing

The formatter uses `std::to_chars` with general format and explicit precision when available.
On targets where libc++ narrows an extended `long double` to `double`, or when the overload is missing, it uses an output stream with `std::locale::classic()`.
The stream has its own locale.

taoPQ handles infinities and NaNs directly because native parsers differ in the NaN payloads they accept.
For decimal numbers, the parser selects `std::from_chars` independently of the formatter. Both parsing paths reject a leading `+` and require complete consumption.
When `long double` and `double` have the same precision and exponent range, the parser can use the `double` overload for both.
The parser uses the POSIX fallback only when the selected type lacks a `std::from_chars` overload.
The choice is made at compile time. Failed conversions are never retried with a different parser.

Each fallback call owns a private C locale for `strtof_l`, `strtod_l` or `strtold_l` and releases it on success or failure.
This keeps conversions usable during static destruction. If locale creation fails, that call throws `tao::pq::error` and the next call can try again.

Run `ctest --preset dev -R '^floating_point_parameters$' -V` against the test database.
This [integration test](../test/integration/floating_point_parameters.cpp) checks array cardinality and values, dynamic bindings and typed COPY using PostgreSQL comparisons.
It also reads decimal results into all three floating-point types, rejects decimal commas and leading plus signs, and accepts positive exponent signs.
It reads arrays back through ordinary results and typed COPY. Round trips through PostgreSQL `text` check signed zero and precision without rounding `long double` to `float8`.

The test runs in a separate process with the C numeric locale and repeats with a decimal-comma locale when available.
It checks that successful and failed conversions preserve `LC_NUMERIC`.
On POSIX systems with a decimal-comma locale, two threads also format and parse values concurrently with different numeric locales.

Verbose output identifies the selected locale or reports that only the C locale ran.
Set `TAOPQ_TEST_NUMERIC_LOCALE` to require a specific installed decimal-comma locale.
The test fails if the locale is unavailable or uses another decimal separator.
Linux CI requires this check with both libstdc++ and libc++.

```sh
TAOPQ_TEST_NUMERIC_LOCALE=de_DE.UTF-8 \
   ctest --preset dev -R '^floating_point_parameters$' -V
```

### Checking standard library support

Run the [floating-point unit test](../test/unit/floating_point.cpp) under each toolchain with verbose output.

```sh
ctest --preset dev -R '^floating_point$' -V
```

The test checks conversions in the initial C locale and then installs a custom global C++ locale without changing `LC_NUMERIC`.
An ordinary output stream must write `1.234,5` while taoPQ must write and parse `1234.5` and reject `1.234,5`.
This exercises decimal separators and digit grouping without requiring an installed decimal-comma locale.
The test checks that conversions preserve the application's locale and restores the original C++ locale afterwards.

The test also reports native `std::to_chars` and `std::from_chars` support separately for each type.
It reads standard-library output with taoPQ and parses taoPQ output with the standard library.
Missing or inaccurate standard-library operations indicate a need for a fallback. Only failures of taoPQ's contract fail the test.
The report does not configure the library or require running target binaries during a cross-build.

Check the reported significand width and exponent range. The value immediately above one detects loss of precision on platforms with a wider `long double`.
The smallest subnormal and largest finite values also test the exponent range.
Results on platforms where `long double` matches `double` cannot establish extended-precision support.

## Testing connection encodings

Use a UTF-8 test database and a UTF-8 client connection. The `connection` test also requests a LATIN1 client to check that direct and pooled connections reject it.
If `PGCLIENTENCODING` specifies another default, include `client_encoding=UTF8` in `TAOPQ_TEST_DATABASE` so connection creation succeeds.

To exercise rejection of a non-UTF-8 database independently, optionally provide a second connection string.

```sh
createdb --template=template0 --locale=C --encoding=LATIN1 \
   taopq_latin1
db='dbname=taopq_latin1 client_encoding=UTF8'
export TAOPQ_TEST_NON_UTF8_DATABASE="$db"
ctest --preset dev -R '^connection$'
```

## Testing callback reentrancy

The [recursion guard unit test](../test/unit/recursion_guard.cpp) checks that rejecting a nested call leaves the outer guard active and that returning or throwing clears the flag.
The guard borrows a flag from the connection, COPY reader or COPY writer for the duration of the operation. It provides no synchronization between threads.

Run the unit test and the PostgreSQL integration tests together with

```sh
ctest --preset dev -R \
   '^(recursion_guard|callback_reentrancy)$'
ctest --preset dev -R \
   '^(notifications|table_(reader|writer))$'
```

The [writer tests](../test/integration/table_writer.cpp) exercise recursive calls during conversion, serialization, chunked writes and cleanup.
`test_abort_deadline()` deliberately changes libpq's COPY state and the connection timeout during a write to verify that automatic abort uses the original deadline without relying on elapsed time.

In the [notification tests](../test/integration/notifications.cpp), use `receive_until()` to process buffered notifications before waiting for socket input.
Keep the listener alive throughout `receive_until()`, even if a handler removes it from application state.
To check that a listener has stopped receiving messages, send a final message from the same sender on a channel that remains subscribed.
As in `check_channel_delivery()`, wait for delivery and check the entire sequence. This avoids relying on a delay to infer that a notification was absent.

For tests that need a specific delivery path, use `wait_for_input()` with the same five-second deadline across retries. Readability alone does not guarantee a complete notification.

## Testing the text COPY parser

The [copy_parser unit test](../test/unit/copy_parser.cpp) exercises `tao::pq::internal::parse_copy_row()` independently of libpq and the reader.
Run it without a database after configuring the development build.

```sh
cmake --build --preset dev --target taopq_test_copy_parser
ctest --preset dev -R '^copy_parser$'
```

The parser borrows two non-overlapping writable spans. The first contains exactly one default text COPY row,
including the final newline. No trailing NUL is required. The second has one pointer slot per expected column.
The parser splits fields at tabs and decodes escapes in place without allocating on success.
Only a complete `\N` field yields a null pointer. Other pointers refer to NUL-terminated strings in the supplied buffer,
including empty strings. Keep the buffer alive and unchanged while using those pointers.
A bare newline represents an empty field for one column or an empty row for zero columns.

Malformed input or a column count mismatch throws `tao::pq::result_error`. Byte offsets in diagnostics start at zero.
Both spans may already have been modified when parsing fails. Discard their contents before reuse.
The tests cover truncated rows, buffers without a trailing NUL and writes at the boundaries of both spans.

## Formatting

Use clang-format 22.x or 23.x locally with the repository's [`.clang-format`](../.clang-format).
CI uses the latest available 23.x release. If the results differ, follow CI.

Run this check from the repository root to verify all tracked C++ files without modifying them.

```sh
git ls-files -z -- '*.hpp' '*.cpp' |
   xargs -0 clang-format --dry-run --Werror
```

## Static analysis

CI uses the runner's clang-tidy with the checks listed in [`.clang-tidy`](../.clang-tidy).
Add checks by name so that toolchain upgrades do not enable new rules automatically.
Use `clang-tidy --verify-config` to validate the configuration and `clang-tidy --list-checks` to inspect the active checks.
CI treats clang-tidy findings as errors.
The [clang-analyze workflow](../.github/workflows/clang-analyze.yml) runs the Clang Static Analyzer separately with `scan-build --status-bugs` and fails on findings.
When the build fails and reports are available, download the `clang-analyze` artifact from the workflow run summary.
Extract the archive and open `index.html` in the run subdirectory. Follow a finding's link to inspect the source and the execution path the analyzer followed.

For a dead store in a test, check whether the next read follows an expected exception.
Clang can miss that path when the test exits on normal return from the operation.
Use [`internal::expect<E>()`](../test/utils/expect.hpp) to check the exception type.
When the test also checks the exception's contents, keep the operation and its handler together in a helper so the caller can check the resulting state.

## Checking toolchain versions

The [Windows clang-cl job](../.github/workflows/windows.yml) runs [`retry_transaction`](Test-Coverage.md#transactions-retries-and-prepared-statements) with `/O2` in the full Release suite.
It then builds the test and its library dependencies in `build/ci-od` with `/Od /DNDEBUG` and runs only that test with verbose output.
The second run uses the same compiler, SDK, PostgreSQL installation and text length setting. It runs even if the optimized suite fails, and either failure fails the job.

To reproduce the comparison, use the workflow's two Release configurations and build `taopq_test_retry_transaction` in each.
With the [test database configured](#build-and-test), run `ctest -V -R '^retry_transaction$'` in each build directory in turn.
Compare the counters and pool state before attributing a failure to optimization.

When clang-cl inlines [`retry_transaction_impl()`](../include/tao/pq/connection.hpp), the caller's exception handler can read a stale copy of a local variable updated by the work callback.
[LLVM issue #256723](https://github.com/llvm/llvm-project/issues/256723) includes a standalone reproducer.
On Windows x64, clang-cl 22.1.3 reported zero interrupted commits with `/O2` and one with `/Od` without the workaround.
The same problem affects both direct and pooled callers in optimized probes with clang-cl 22.1.6 and 23.1.3.
For Clang targeting the MSVC ABI, `[[clang::noinline]]` keeps the retry loop and its exception handlers separate from the caller while allowing the compiler to inline the callback.

Before removing the attribute, verify that supported clang-cl versions preserve callback writes without it.
Test both direct and pooled calls with an exception from the work function or commit, including after a retry.
Check the optimized assembly to confirm that the compiler actually inlined the retry loop and that the caller reads the updated value after unwinding.

The [macOS workflow](../.github/workflows/macos.yml) runs GCC in Debug mode because inlining can mask a conflict between libstdc++ and libc++.
The [nested exception test](../test/unit/nested_exception.cpp) checks for a stored cause before rethrowing it. Run it without a database with `ctest --preset dev -R '^nested_exception$'`.

The `ci` preset enables version reporting by default.
For other presets, enable it at configure time with `-DTAOPQ_REPORT_VERSIONS=ON`.
CMake reports its version, generator, C++ compiler and compiler path.
The build runs a small executable that prints the standard library version and the linked libpq version.
If `TAOPQ_TEST_DATABASE` is set, it also queries the server version.
To repeat the build-time checks, run `cmake --build --preset ci --target report_versions`.

### PostgreSQL version coverage

CI checks the linked libpq and connected server against `TAOPQ_TEST_LIBPQ_MAJOR` and `TAOPQ_TEST_SERVER_MAJOR`.
Both checks are optional locally. Set `TAOPQ_TEST_DATABASE` when checking a server.
The version requirements apply to major releases so that patch updates are picked up automatically.

| libpq | PostgreSQL server | Jobs |
|---|---|---|
| 17 | 15 | GCC 13 on Ubuntu 24.04 |
| 17 | 17 | macOS and Windows |
| 18 | 18 | GCC 15 on Ubuntu 26.04 x64 |
| 19 | 15 | Clang 18 with libc++ 18 on Ubuntu 24.04 |
| 19 | 19 | Clang 18 with libstdc++ on Ubuntu 24.04 (default flags) |

Other Linux jobs reuse the installed libpq if it is at least version 17.
The remaining compiler jobs use PostgreSQL 19 on Ubuntu 24.04 and PostgreSQL 18 on Ubuntu 26.04.
Sanitizers and coverage use PostgreSQL 18. The minimum-CMake job runs without a server.

### Explicit text lengths in CI

Most compiler jobs enable [explicit text lengths](Parameter-Type-Conversion.md#explicit-text-lengths) to exercise the undocumented libpq behavior across platforms.
This includes Linux jobs pinned to each supported libpq major and jobs that pick up the runner's installed client.
The [`text_input` integration test](Test-Coverage.md#allocation-and-binding) checks that ordinary and prepared queries respect the supplied length and retain text semantics.

The following jobs keep the default path on each platform.

* Linux with GCC 14 or Clang 20
* macOS 15 with Apple Clang
* Windows Server 2022 with MSVC

ASan and UBSan enable explicit lengths. TSan, LSan and code coverage use the default path.
The workflows set `TAOPQ_USE_EXPLICIT_TEXT_LENGTHS` at configure time. The CMake presets leave it off by default.

## Test an installation

The standalone consumer project checks the installed CMake package, including version acceptance and rejection.
Pass `-DTAOPQ_PG_CONFIG=/path/to/pg_config` to the consumer configure step to check that a competing installation cannot supply unrelated server headers.
Enable `TAOPQ_TEST_PKG_CONFIG` to check the pkg-config metadata as well.
After building the `release` preset, run the following commands.

```sh
cmake --install build/release --config Release \
   --prefix "$PWD/build/stage"
cmake -S test/installation -B build/consumer \
   -DCMAKE_PREFIX_PATH="$PWD/build/stage" \
   -DTAOPQ_TEST_PKG_CONFIG=ON
cmake --build build/consumer --config Release --parallel 4
ctest --test-dir build/consumer -C Release --parallel 4 \
   --output-on-failure --no-tests=error
```

## Other targets and presets

* Build just the library with `cmake --build --preset dev --target taopq`.
* Clean compiled files with `cmake --build --preset dev --target clean`.
* Use `ci` for Release builds with tests or [`release` for installation](Installation.md#installing-from-source).
* With a supported compiler, substitute `asan`, `ubsan`, `tsan` or `lsan` for `dev` in the separate configure, build and test commands to run with AddressSanitizer, UndefinedBehaviorSanitizer, ThreadSanitizer or LeakSanitizer respectively.

## Release review roadmap

Review one area at a time in the suggested order below.
Settle the public contracts and safety guarantees first so they guide simplification, documentation and performance work.
Keep findings and decisions in the review report. When assumptions, contracts, evidence or guidelines change, revisit only the conclusions they affect.

| # | Review | Focus |
|---|---|---|
| 1 | Public API consistency | Compare names, signatures, overloads, return types and ownership across related APIs. Flag surprising differences. |
| 2 | Lifetime and exception safety | Trace borrowed values, temporaries and callbacks across operations. Check invalidation, cleanup and observable state after failure. |
| 3 | Complexity and simplification | Identify redundant state, duplicated logic and unnecessary abstractions. Consider the cost to callers and maintainers. |
| 4 | Documentation | Check coverage, consistency and discoverability. Verify that examples use the recommended APIs and respect their contracts. |
| 5 | Performance | Identify unnecessary work, resource consumption and scaling problems. Assess complete operations and their costs to callers. Measure performance-sensitive trade-offs before accepting additional complexity. |
| 6 | Compatibility and release readiness | Assess source, behavioral, binary and build compatibility. Verify [supported environments, upgrades, release artifacts and independent consumers](#release-checklist). Resolve release blockers and document remaining limitations. |

## Compatibility

- Before 1.0, favor design corrections over compatibility. Keep compatibility
  aliases only for concrete migration needs.
- From 1.0, preserve source, behavioral and build compatibility within each
  stable major version. Cover public headers, APIs, customization points,
  version macros and documented build interfaces.
- Exclude `tao::pq::internal` and internal headers. Transitive includes and
  exact diagnostic wording can change unless guaranteed. Investigate gaps
  before classifying undocumented interfaces as private.
- Documented public requirements and guarantees are commitments. Stronger
  preconditions, weaker guarantees, higher minimum requirements and dropped
  support break compatibility, even through documentation alone.
- Assess source, behavioral, binary and build effects separately. Check
  overload resolution, constraints, defaults, exception specifications,
  lifetimes and silent changes to data interpretation, even in fixes.
- Avoid needless ABI changes. We do not guarantee binary compatibility
  across versions. Rebuild taoPQ and dependent code with matching headers.
- Weigh migration costs. Prefer documented replacements and deprecation
  before removal. Consider builds that treat deprecation warnings as errors.
- If correctness conflicts with a public contract, prioritize correctness.
  Discuss alternatives, compatibility, migration and versioning with the
  maintainer before changing the contract. Never redefine valid usage as
  misuse to accommodate an implementation limitation.

## Versioning

Apply [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html) to taoPQ's public API, documented behavior and build requirements.
Use the [compatibility policy](#compatibility) to classify changes.
From 1.0, use patch releases for compatible fixes, minor releases for compatible additions and deprecations, and major releases for breaking changes.
Distinguish development builds and prereleases from stable releases. Never replace a published release under the same version.

Update the numeric `VERSION` in the top-level `project()` call for each release.
CMake generates the version macros exposed by `tao/pq/version.hpp`, the CMake package version and `taopq.pc` from that value.
Use the `taocpp::taopq` target to pick up both the source and generated headers.
For 0.x releases, a versioned CMake request must match the major, minor and patch (`ExactVersion`). Avoid version ranges for 0.x because CMake checks only the lower endpoint with this policy.
From 1.0, the package accepts the requested version or a newer release within the same major version (`SameMajorVersion`).
An explicit `EXACT` request requires the specified version. An unversioned request skips the version check.

## Release checklist

1. Identify the candidate revision and the previous release used for comparison. Assess changes to public contracts and [requirements](Requirements.md) against the [compatibility policy](#compatibility).
2. [Build and test](#build-and-test) from a clean checkout. If distributing a source archive, verify its sources, build files and license and test the unpacked archive.
3. Check minimum and representative supported configurations. [Compile public headers independently](#testing-public-headers).
   Record the [toolchain](#checking-toolchain-versions), standard library, build-time and runtime libpq and [server versions](#postgresql-version-coverage). Distinguish prerequisites, supported environments and actual test coverage.
4. [Install into a clean prefix](#test-an-installation) and relocate it. Check the library, public and generated headers, license and dependency metadata.
   Build, link and run independent CMake and pkg-config consumers without relying on the source or build tree. Test [FetchContent](Installation.md#using-fetchcontent) pinned to the candidate's published commit hash.
5. Check the tag and release artifacts against the [version metadata](#versioning). Verify that CMake accepts compatible version requests and rejects incompatible ones.
6. Rebuild and run unchanged clients from the comparison release against the installed package. Include generic code and customizations.
   Check for silent changes in behavior or data interpretation. For intentional breaks, follow the [migration instructions](Migration.md) and verify the result.
7. Prepare version-specific release notes covering user-visible changes, fixes, deprecations, support changes, migration and rebuild steps, and known limitations.
8. Resolve defects affecting supported use, public contract violations and broken project packages before release.
   Settle API, ownership, compatibility and support decisions before 1.0 and confirm them for the 1.0 release.
9. For remaining regressions, limitations and verification gaps, base the release decision on the affected users, severity, available workarounds and uncertainty.
   Optional improvements and third-party packaging can wait. Record the decision and explain any accepted regressions, limitations or gaps in verification.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
