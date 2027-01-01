# Specialized testing and CI

[Maintenance](README.md)

Run commands from the repository root. Start with [Build and test](../doc/Development.md#build-and-test) for setup and [Test coverage](Test-Coverage.md) to choose tests.
For integration tests, configure a [dedicated database](../doc/Development.md#full-suite). Tests create and drop tables.

- **Build** · [Options](#build-options) · [Presets and sanitizers](#other-targets-and-presets) · [Public headers](#testing-public-headers) · [Installation](#test-an-installation)
- **Tests** · [Adding a test](#adding-a-test) · [Pipeline recovery](#pipeline-recovery) · [Examples](#examples-and-excerpts) · [Floating point](#floating-point-conversion-contract) · [Text lengths](#testing-explicit-text-lengths) · [Encodings](#testing-connection-encodings) · [Callbacks](#testing-callback-reentrancy) · [COPY](#testing-copy-transfers) · [SQLSTATE](#sqlstate-coverage)
- **CI** · [Static analysis](#static-analysis) · [Toolchain versions](#checking-toolchain-versions) · [PostgreSQL versions](#postgresql-version-coverage) · [Explicit text lengths](#explicit-text-lengths-in-ci)
- **Investigations** · [clang-cl retry failures](#investigating-clang-cl-retry-failures) · [Nested exceptions on macOS](#investigating-nested-exceptions-on-macos)

## Adding a test

Extend a nearby test or add a new file under [test/unit](../test/unit/)
or [test/integration](../test/integration/). Use [`TEST_ASSERT`](../test/utils/macros.hpp)
so checks stay active in Release builds. Register a new test in the
corresponding `taopq_add_tests` list in [test/CMakeLists.txt](../test/CMakeLists.txt)
without the `.cpp` suffix.

After [configuring the dev preset](../doc/Development.md#unit-tests),
rebuild and run a single test by name. For example, to check
[copy_parser.cpp](../test/unit/copy_parser.cpp), run

```sh
cmake --build --preset dev --target taopq_test_copy_parser
ctest --preset dev -R '^copy_parser$'
```

## Testing transaction retries

In [`retry_transaction`](../test/integration/retry_transaction.cpp), vary
the state of the managed transaction while keeping the SQL error fixed.
Raise `40001` on the server so the transaction actually fails. After a
savepoint rollback the same exception can escape through a healthy parent.
Check attempt and callback counts **and** query the stored rows. An idle
connection alone cannot distinguish commit from rollback.

To fail automatic savepoint rollback deterministically, keep the child
alive while catching `serialization_failure`, set an already expired
connection deadline and rethrow. Check `timeout_reached` through
`transaction.destructor_rollback_failed` and the original SQL exception
at the caller. Expiring the deadline earlier can fail the query itself.

To test exhaustion between attempts, hold the only pool slot from
`on_retry` until the helper returns or throws. Verify that the callback
acquired the slot so an exception inside the callback cannot pass for a
failed checkout on the next attempt.

## Pipeline recovery

Use temporary tables and check the stored rows after recovery. In
[`pipeline_mode`](../test/integration/pipeline_mode.cpp), distinguish
`pipeline_aborted` before the marker from `in_failed_sql_transaction`
in the next group of a failed explicit transaction. Finish the pipeline
before rolling back the transaction or savepoint. Verify that a flush
request can expose a successful insert that later rolls back.

In [`transport_failure`](../test/integration/transport_failure.cpp), forbid
`PQpipelineSync()` during destruction of an unsynchronized pipeline. Check
that the connection closes both with an unread response and after a flush
request and successful retrieval. Allow normal socket waits during setup
and arm the interception only around release of the final pipeline owner.

Check response order around local failures. A rejected submission adds
no response. A conversion error after retrieval leaves the next response
due. Keep later commands and markers queued so a misplaced read is visible.

For late streaming errors, produce two rows before division by zero.
Test both two one-row chunks and one full two-row chunk in the blocking test.
In [`nonblocking`](../test/integration/nonblocking.cpp), use `forbid_wait()`
and `next()` through the last marker. Check the error, skipped command,
marker and next group without relying on sleeps or packet boundaries.

## Build options

Run these commands from the repository root with the [build requirements](../doc/Requirements.md) installed.

With `BUILD_TESTING=ON` (the default), unit tests are always built.
Set `TAOPQ_BUILD_INTEGRATION_TESTS=OFF` to build only unit tests or `BUILD_TESTING=OFF` to disable all tests.
To compile only the library and unit tests, use a separate build directory.

```sh
cmake -S . -B build/unit \
   -DTAOPQ_BUILD_INTEGRATION_TESTS=OFF \
   -DTAOPQ_BUILD_EXAMPLES=OFF
cmake --build build/unit --config Debug --parallel 4
ctest --test-dir build/unit -C Debug --parallel 4 \
   --output-on-failure --no-tests=error
```

The `ubsan` preset enables `TAOPQ_TEST_UBSAN` to verify that sanitizer errors terminate the test process.

The build and test presets run up to four jobs in parallel by default. To select a job count based on the available CPUs, pass `--parallel` to the individual build and test commands. On systems with `nproc`, [configure the test database](../doc/Development.md#full-suite) before running the full suite.

```sh
cmake --preset dev
cmake --build --preset dev --parallel "$(nproc)"
ctest --preset dev --parallel "$(nproc)"
```

## Other targets and presets

* Build just the library with `cmake --build --preset dev --target taopq`.
* Clean compiled files with `cmake --build --preset dev --target clean`.
* Use `ci` for Release builds with tests or [`release` for installation](../doc/Installation.md#installing-from-source).
* With a supported compiler, substitute `asan`, `ubsan`, `tsan` or `lsan` for `dev` in the separate configure, build and test commands to run with AddressSanitizer, UndefinedBehaviorSanitizer, ThreadSanitizer or LeakSanitizer respectively.

## Examples and excerpts

Put each complete example in `example/<name>/main.cpp` and add its directory
name to [example/CMakeLists.txt](../example/CMakeLists.txt) and the [examples index](../example/README.md).
Read `TAOPQ_CONNECTION_STRING` with `std::getenv` and use an empty connection
string if it is unset. The [CTest launcher](../test/run_example.cmake)
rejects a missing, empty or whitespace-only `TAOPQ_TEST_CONNECTION_STRING`
before starting the program. It overrides `TAOPQ_CONNECTION_STRING` with
the validated value, even when the caller supplied a standalone setting.
Keep connection strings out of build files and command lines.

Keep the [transaction retry example](../example/transaction_retry/main.cpp)
on one connection with temporary tables initialized before the retry loop.
Have PostgreSQL raise SQLSTATE `40001` after both writes on the first attempt
only. A C++ throw alone leaves the transaction healthy and prevents automatic
replay. Avoid competing sessions and sleeps. Verify two attempts, a returned
and stored balance of seven items and one committed reservation for three.
Run `ctest --preset dev -R '^transaction_retry$' -V` for the example.
The separate `retry_transaction` test covers the helper's contract.

Keep the [pipeline example](../example/pipeline/main.cpp) bounded to two
outstanding groups. Submit the third after reading the first marker and
before reading the second group. Check the expected duplicate and skipped
response, consume all markers and verify the committed IDs on the same
connection after `finish()`. Keep the scheduling excerpt in
[Pipeline Mode](../doc/Pipeline.md#running-two-groups-at-a-time) in sync.

Use [`attempt.hpp`](../example/attempt.hpp) to complete individual attempts
and [`poll.hpp`](../example/poll.hpp) to drive several sockets on one thread.
For [`query_stream`](../doc/Event-Loop.md#streaming-a-query), poll once per
turn in [`multiplexed`](../example/multiplexed/main.cpp). Keep the stream
runnable after every chunk and watch the socket only on `std::nullopt`.
Exercise manual I/O separately in the [multiplexed tests](../test/integration/multiplexed_queries.cpp).
For cancellation midstream, hold an advisory lock on another connection
and deliver a full chunk before cancelling. This proves execution started
without relying on a delay.

The [cancellation example](../example/cancellation/main.cpp) waits directly
with `PQsocketPoll()` until execution time runs out. Keep that transition
separate from cleanup expiry, which ends recovery. After changes to the
shared poller, run

```sh
ctest --preset dev -R \
  '^(multiplexed.*|query_stream|cancellation|nonblocking_pool|session_reset)$'
```

For examples that require another framework, use a standalone project in
`integration/<name>/` instead. Give each integration its own CMake project
and sources, including any wait helpers. Each [framework project](../doc/Integrations.md)
must build from a copy of its directory, including the task variants.
Find only the installed taoPQ package and the dependencies needed by that
integration.
Keep framework dependencies out of the parent build, presets and exported
package. Keep framework build settings such as Qt's `AUTOMOC` local to
the target.
Follow the [naming guidelines](../agents/Development.md#naming) for the Qt exception.

Link each project from the [examples index](../example/README.md). Update
the [framework comparison](../doc/Integrations.md), prerequisites, CI coverage,
build commands and expected output together. Where practical, use the same
query and deadline so readers can compare how each event loop handles them.
Drive `connect_start()` and `execute_start()` through `poll()` and `interest()`
or await them in a taoPQ task.
Use manual I/O for examples that teach streaming, pipelines or socket handling.

Use the marked [Linux matrix entry](../.github/workflows/linux.yml) to
install framework dependencies after taoPQ has been built, tested and
installed. Run these checks on library changes too, since an integration
can break without changes to its own source.

Give each project its own five-minute CI step. From the checkout root,
call the [framework CI script](../.github/scripts/test-framework.sh) with
`SOURCE_DIR EXECUTABLE MODE [TIMEOUT]`. It builds each project in Release
mode under `build/<source-dir>` against the installation in
`$RUNNER_TEMP/taopq`. Pass the project's executable name explicitly.

- Use `database` for all examples, the task driver tests and the Qt query tests.
  This mode runs the executable through the [guarded launcher](../test/run_example.cmake).
- Use `standalone` only for tests that need no database, such as the
  Boost.Asio, GLib, libevent and libuv socket tests.

The execution timeout defaults to 30 seconds. Allow `45s` for each Qt query test.

After the guarded run, the script runs each `integration/` executable again
with `TAOPQ_CONNECTION_STRING=invalid_connection_option=1` for that process
only. This fails during option parsing, before any database connection.
Require exit status 1 and the option name on standard error within five
seconds. A timeout or crash must fail CI. Match the option name so the
check works with localized libpq messages.

Exercise failure paths that affect the integration, including connection
failure, deadline expiry and cleanup of outstanding waits. Check that the
loop exits, that only libpq closes its socket and that callback state
outlives pending callbacks. Stop watching before releasing pending attempts.
Preserve SQLSTATE in SQL diagnostics and use `operation deadline expired`
when one deadline covers both connecting and executing.
Keep application policies such as retries out
of examples unless they are the subject of the example.

When a documented behavior needs more than a successful example run to
verify, put a focused test in `test/framework/<name>/`. Build the example's
actual sources with a separate test driver. Keep the example independently
buildable.

The [Boost.Asio](../test/framework/boost_asio/wait.cpp),
[GLib](../test/framework/glib/wait.cpp),
[libevent](../test/framework/libevent/wait.cpp) and
[libuv](../test/framework/libuv/wait.cpp) tests use POSIX socket pairs.
Run them directly without PostgreSQL. From the checkout root, use the
installation prefix and dependencies for the
[framework examples](../doc/Integrations.md#build-and-run).

```sh
for name in boost_asio glib libevent libuv; do
  dir="build/framework-$name"
  cmake -S "test/framework/$name" -B "$dir" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$HOME/.local"
  cmake --build "$dir"
  "$dir/${name}_wait"
done
```

Keep the peer silent to exercise deadline expiry. Request both directions
when only writing is possible, then leave a byte unread across successive
read waits to check rearming. Verify the borrowed socket still works after
cleanup. The Asio test also checks peer hangup. The libuv test requires
the loop to close cleanly after both readiness and expiry.

The GLib, libevent and libuv projects build [the same test](../test/framework/task_driver.cpp)
against each example's `request.hpp`. The shared test passes `time_point::min()`
to `run()` and checks that expiry prevents the first poll.
The [Qt test](../test/framework/qt_task/task.cpp)
uses the same [database operations](../test/framework/task_queries.hpp) and
checks the completion signals and destruction of a pending runner by its parent.
It also yields between connecting and submitting a query to exercise session ownership across turns.
The event loop keeps completed runners alive across scenarios to catch duplicate signals
even when one callback queues another. Each scenario disconnects its local checks
before their captured variables go out of scope.

Each test [checks progress between dispatches](../test/framework/task_queries.hpp)
across two consecutive yields, an advisory-lock wait and another yield.
Checking only the final answer would also pass if the driver consumed yields inline.
GLib, libuv and Qt also check abandonment with a continuation queued.
Each test checks SQL error propagation after a yield and reuses the connection
in a task that switches sockets. For the shared timeout test, let the driver
start the blocked query after the yield. If the child has already requested
I/O, [wait for readiness](../doc/Event-Loop.md#awaiting-operations) before
awaiting it. Yielding in the parent does not satisfy that requirement.
Keep the advisory lock until expiry and check that abandonment closes the connection.

With `TAOPQ_TEST_CONNECTION_STRING` set for a dedicated database, run

```sh
for name in qt glib libevent libuv; do
  dir="build/${name}_task_test"
  cmake -S "test/framework/${name}_task" -B "$dir" \
    -DCMAKE_PREFIX_PATH="$HOME/.local"
  cmake --build "$dir"
  cmake -DEXAMPLE="$PWD/$dir/${name}_task_test" -P test/run_example.cmake
done
```

For GLib, run both tests with `G_DEBUG=fatal-warnings` on a private
`GMainContext`. An iteration can wake without dispatching a source.

- In the [socket test](../test/framework/glib/wait.cpp), leave the old
  descriptor readable after switching. Verify that only the new one
  triggers dispatch and that the destroy notifier runs on completion,
  timeout and explicit source destruction.
- In the [task test](../test/framework/glib_task/turns.hpp), use
  `g_main_context_query()` to inspect socket watches.
  At the yield after the blocked query finishes,
  verify that the source remains attached without the query's socket.
  For the socket switch, hold back each result with an advisory lock.
  Server messages can still make the socket readable. Check the registered
  socket and directions against the task's interest and verify that the
  other database socket is absent. Check that the source's ready time
  equals the original deadline at both waits and let both queries finish.
  Destroy the source during a yield and during a socket wait. Releasing
  the request closes the connection only when it owns a pending query.

For libevent, install `libevent-dev` on the marked Linux runner and use
`libevent_core` through pkg-config. In both tests, check expiry at
`time_point::min()` and use `event_active()` to deliver an early
`EV_TIMEOUT` without waiting for the clock. Verify that the rearmed event
still has a pending timeout.

- In the [socket test](../test/framework/libevent/wait.cpp), check that a
  one-shot wait leaves the private event base empty before rearming.
  Switch descriptors with unread data on the old socket. After an early
  timeout, verify that the same wait still reports a read. Destroy a
  pending wait, then make its socket readable and verify that no callback runs.
- In the [task test](../test/framework/libevent_task/turns.hpp), hold back
  the query result with an advisory lock. Remove the event before activating
  it so server messages cannot add read readiness. Verify that the timeout
  causes no input read and that the rearmed socket and directions match the
  task's interest. Release the lock and let the query finish.

In the [libuv task test](../test/framework/libuv_task/turns.hpp), isolate
the idle and timer callbacks to check deadlines without sleeping.

- Set the request's deadline to `time_point::min()` just before the idle
  callback or inside the resumed coroutine. The first case must prevent
  resumption. The second must reject the late result.
- Force an early timeout during a yield and a blocked query. Stop the
  one-shot timer and call its callback directly. For the blocked query,
  check the initial delay and shorten the deadline by one second before
  firing the timer. This exposes reuse of the initial delay even if both
  calls occur in the same millisecond. Check each delay with
  `uv_timer_get_due_in()` before the loop updates its cached time.
  Verify that the yield stays pending and that the socket watch survives
  without an input read. Let both tasks finish.
- Across yields and socket waits, check that the timer stays active and
  that `uv_now()` plus `uv_timer_get_due_in()` stays constant. Restarting
  the timer could otherwise extend the wait. Check that the idle handle
  and socket watch alternate. For abandonment, drain close callbacks
  before releasing the request and check the connection afterward.

The [Qt reuse test](../test/framework/qt/reuse.cpp) restarts one `SumQuery`
with different operands directly from both completion slots. Queued delivery
would hide a reset that happens after signal emission.
The [failure test](../test/framework/qt/failures.cpp) overflows an integer
sum on PostgreSQL, checks SQLSTATE `22003` and starts a successful query
directly from the failure slot. A silent loopback server checks
that destroying the parent closes a pending connection without a signal
and that the ten-second deadline reports one failure.

Build the query tests with Qt Network in addition to the
[Qt example prerequisites](../doc/Integrations.md#qt).
Use the same installation prefix and dedicated test database.

```sh
dir=build/framework-qt
cmake -S test/framework/qt -B "$dir" -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build "$dir"
for target in qt_reuse qt_failures; do
  QT_FATAL_WARNINGS=1 cmake -DEXAMPLE="$PWD/$dir/$target" \
    -P test/run_example.cmake
done
```

For a contiguous excerpt, place `<!-- source: example/tutorial/main.cpp -->`
immediately above the `c++` fence, substituting the actual source path.
Use the same convention for framework examples under `integration/` and regression tests under `test/`.

The README and Getting Started share the complete first program from [Installation](../doc/Installation.md#run-a-first-query). The website uses the README block. Mark both copies with `<!-- source: doc/Installation.md -->`.

Run the [documentation checks](../doc/Development.md#checking-documentation).
Review the surrounding prose against the overload constraints, defaults,
lifetime requirements and failure paths.

### Running examples

With the [dev preset and a dedicated test database](../doc/Development.md#full-suite)
configured, run these commands from the repository root.

```sh
cmake --build --preset dev
ctest --preset dev -L example -V
```

Run any integration tests referenced by excerpts too.

With `TAOPQ_BUILD_EXAMPLES=ON` (the default), the integration suite includes
all [example programs](../example/README.md).
The notification, event-loop and COPY examples share a [polling helper](../example/attempt.hpp). The [integration test helper](../test/utils/attempt.hpp) checks the `interest()` return type at compile time and validates the descriptor and requested events before waiting.

CTest requires `TAOPQ_TEST_CONNECTION_STRING` for these examples. Use `-V` to see CTest output.
When run directly, each example uses `TAOPQ_CONNECTION_STRING` if set to a nonempty connection string or URI.
Otherwise it passes an empty connection string to libpq, which reads its [environment variables](https://www.postgresql.org/docs/17/libpq-envars.html).
For example, set `PGDATABASE=taopq_test` to select a database by name.

### Callback task groups

Install all four [framework dependencies](../doc/Task-Groups.md#choose-a-framework)
and set `TAOPQ_TEST_CONNECTION_STRING` for a dedicated database.
The [shared test](../test/framework/task_group/main.cpp) includes all four
adapters in one translation unit. Build it against installed headers.

```sh
dir=build/task_group_test
cmake -S test/framework/task_group -B "$dir" \
  -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build "$dir"
G_DEBUG=fatal-warnings QT_FATAL_WARNINGS=1 \
  cmake -DEXAMPLE="$PWD/$dir/task_group_test" -P test/run_example.cmake
```

Check that destroying a group inside a poll suppresses delivery and that
a completion callback can destroy the group or submit another task.
For libuv, destroy the group before running close callbacks and check
`uv_loop_close()` after draining them. For Qt, process events after
destroying the context and destroy a group from a nested event loop.
The test registration also injects scheduling and rearming failures and
an early timeout without relying on the framework's clock.

### Direct task awaits in Asio

The [Asio task tests](../test/framework/asio_task/CMakeLists.txt) use the installed package on POSIX.
Install both sets of Asio headers and set [`TAOPQ_TEST_CONNECTION_STRING`](../doc/Getting-Started.md#build-and-run) for a dedicated database.
Run the CTest project directly. Its tests use the same database guard as the main suite.

```sh
cmake -S test/framework/asio_task -B build/asio_task \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build/asio_task
ctest --test-dir build/asio_task --no-tests=error --output-on-failure
```

Set `ASIO_INCLUDE_DIR` to the directory containing `asio.hpp` if needed.
Expect one test per library. With Boost 1.92 or newer, two more tests enable a version namespace and include both headers in opposite orders.

The [Linux integration job](../.github/workflows/linux.yml) runs the individual tests with Boost 1.82.0 and standalone Asio 1.27.0.
Both include orders use Boost 1.92.0 with the same standalone Asio 1.27.0.
To reproduce these four builds, export `RUNNER_TEMP` pointing to an empty temporary directory, run
[`.github/scripts/prepare-asio.sh`](../.github/scripts/prepare-asio.sh) and add
`-DTAOPQ_TEST_ASIO_ROOT="$RUNNER_TEMP/asio"` to the configure command above.
The script verifies the archives on every run, including cache hits.
When changing versions, update the script's checksums and the [expected versions](../test/framework/asio_task/CMakeLists.txt) together.

When updating Asio, verify the [result type and exception checks](../test/framework/asio_task/main.cpp) as well as successful queries.
The [implementation](Implementation-Notes.md#direct-task-awaits-in-asio) relies on an undocumented property of Asio's transformed awaiter.

## Testing public headers

The unit tests for individual result and COPY headers compile convenience methods in separate translation units.
The field tests also take the addresses of conversion specializations so missing definitions fail at link time.
Use `ctest --preset dev -R '_header$'` to run these tests and the logging header test without PostgreSQL.

With `BUILD_TESTING=ON`, the optional `TAOPQ_TEST_HEADERS` check compiles one generated source file per public header, including `<tao/pq.hpp>` and `<tao/pq/version.hpp>`.
It excludes internal headers and the [experimental Asio headers](#direct-task-awaits-in-asio), which have their own tests. The check runs during the build and is enabled in the Linux GCC 13 compiler job. To run it locally in a separate build directory, use

```sh
cmake --preset dev -B build/headers -DTAOPQ_TEST_HEADERS=ON
cmake --build build/headers \
   --target taopq_test_headers --parallel 4
```

## Floating-point conversion contract

Check the [formatting](../doc/Parameter-Type-Conversion.md#floating-point-parameters)
and [parsing](../doc/Result-Type-Conversion.md#floating-point-results) guarantees
with the default rounding mode. Use the [unit test](#checking-standard-library-support)
for standard library support and the integration test for PostgreSQL round trips.

### Testing formatting and parsing

With the test database configured, run

```sh
ctest --preset dev -R '^floating_point_parameters$' -V
```

The [integration test](../test/integration/floating_point_parameters.cpp) checks array cardinality and values, dynamic bindings and typed COPY using PostgreSQL comparisons.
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

### Diagnosing conversion fallbacks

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

## Testing explicit text lengths

Use the [dedicated database](../doc/Development.md#full-suite) and the libpq
you intend to deploy. Run from the repository root in a POSIX shell.
Separate build directories leave the existing `dev` configuration intact.

```sh
(
   set -e
   for setting in ON OFF; do
      dir="build/text-input-$setting"
      cmake --preset dev -B "$dir" \
         -DTAOPQ_USE_EXPLICIT_TEXT_LENGTHS="$setting"
      cmake --build "$dir" --config Debug --parallel 4 \
         --target taopq_test_text_input
      ctest --test-dir "$dir" -C Debug -R '^text_input$' \
         --output-on-failure --no-tests=error
   done
)
```

Both runs should pass. If only `ON` fails, check the runtime libpq and
the [text length probe](Test-Coverage.md#allocation-and-binding) before
enabling the option. The default is `OFF`.

## Testing connection encodings

Use a UTF-8 test database and a UTF-8 client connection. The `connection` test also requests a LATIN1 client to check that direct and pooled connections reject it.
If `PGCLIENTENCODING` specifies another default, include `client_encoding=UTF8` in `TAOPQ_TEST_CONNECTION_STRING` so connection creation succeeds.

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

Run the unit test and the PostgreSQL integration tests with

```sh
ctest --preset dev -R \
   '^(recursion_guard|callback_reentrancy)$'
ctest --preset dev -R \
   '^(notifications|table_(reader|writer))$'
```

The [reader tests](../test/integration/table_reader.cpp) distinguish explicit draining, cancellation and destructor cleanup.
Check that `drain()` discards raw data without decoding, rejects recursive calls and releases the transaction guard while the reader is still alive.
Raise SQLSTATE `57014` in a temporary function to test propagation without a cancellation race.
Use an [expired deadline](../test/integration/deadline.cpp) to verify that incomplete cleanup closes the connection.

The [writer tests](../test/integration/table_writer.cpp) exercise recursive calls during conversion, serialization, chunked writes and cleanup.
`test_abort_deadline()` deliberately changes libpq's COPY state and the connection timeout during a write to verify that automatic abort uses the original deadline without relying on elapsed time.

In the [notification tests](../test/integration/notifications.cpp), use `receive_until()` to process buffered notifications before waiting for socket input.
Keep the listener alive throughout `receive_until()`, even if a handler removes it from application state.
To check that a listener has stopped receiving messages, send a final message from the same sender on a channel that remains subscribed.
As in `check_channel_delivery()`, wait for delivery and check the entire sequence. This avoids relying on a delay to infer that a notification was absent.

For tests that need a specific delivery path, use `wait_for_input()` with the same five-second deadline across retries. Readability alone does not guarantee a complete notification.

## Testing COPY transfers

Run the [reader](../test/integration/table_reader.cpp), [writer](../test/integration/table_writer.cpp), [nonblocking COPY](../test/integration/copy_stream.cpp), [COPY coroutine](../test/integration/task_copy.cpp) and [transport](../test/integration/transport_failure.cpp) tests together.

```sh
ctest --preset dev -R \
   '^(table_reader|table_writer|copy_stream|task_copy|transport_failure)$'
```

- **Recovery.** Insert a sentinel before the savepoint. After a server error, check the failed transaction state, roll back the savepoint and use the parent for another COPY. Verify the persisted rows.
- **Completion.** Use `COPY FROM ... WHERE` to distinguish the server count from the number of submitted rows. Use a deferred unique constraint to make COPY succeed and the enclosing commit fail. Check the table after the failure.
- **Pending reads.** Hold an advisory lock on a second connection and send enough data before the lock to deliver complete rows. Advance until pending without assuming a particular socket boundary. Check the reader's state without touching expired views. Release the lock for successful resumption or keep it held through cancellation.
- **Pending writes.** Overwrite the raw input in place after the writer stalls. Observe a subsequent `put_copy_data` call to prove some input still needed submission, then compare the entire stored value with the original. A pending socket flush alone does not establish that the writer still owns unsent bytes.
- **Pending end-marker flush.** In `check_copy_end_flush()`, arm `fault::flush_pending` from `put_copy_end.result` only when libpq accepts the marker. Reject any subsequent marker submission in `put_copy_end.before`. For both `try_finish()` and `try_abort()`, check write interest, resume on readiness and verify the table contents on the same connection.

Keep `forbid_wait()` active during nonblocking operations. Use the existing bounded readiness helpers, temporary objects and backend-specific lock keys.

## Testing the text COPY parser

The [copy_parser unit test](../test/unit/copy_parser.cpp) exercises `tao::pq::internal::parse_copy_row()` independently of libpq and the reader.
Use the [single-test commands](#adding-a-test) to build and run it without a database.

The parser borrows two non-overlapping writable spans. The first contains exactly one default text COPY row,
including the final newline. No trailing NUL is required. The second has one pointer slot per expected column.
The parser splits fields at tabs and decodes escapes in place without allocating on success.
Only a complete `\N` field yields a null pointer. Other pointers refer to NUL-terminated strings in the supplied buffer,
including empty strings. Keep the buffer alive and unchanged while using those pointers.
A bare newline represents an empty field for one column or an empty row for zero columns.

Malformed input or a column count mismatch throws `tao::pq::result_error`. Byte offsets in diagnostics start at zero.
Both spans may already have been modified when parsing fails. Discard their contents before reuse.
The tests cover truncated rows, buffers without a trailing NUL and writes at the boundaries of both spans.

## SQLSTATE coverage

Keep the [SQLSTATE index](../doc/SQLSTATE.md) aligned with the [dispatch tests](../test/unit/sqlstate.cpp). The [documentation check](../doc/Development.md#checking-documentation) compares both class prefixes and full codes.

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

The `ci` preset enables version reporting by default.
For other presets, enable it at configure time with `-DTAOPQ_REPORT_VERSIONS=ON`.
CMake reports its version, generator, C++ compiler and compiler path.
The build runs a small executable that prints the standard library version and the linked libpq version.
If `TAOPQ_TEST_CONNECTION_STRING` is nonblank, it also queries the server version.
To repeat the build-time checks, run `cmake --build --preset ci --target report_versions`.

### PostgreSQL version coverage

CI checks the linked libpq and connected server against `TAOPQ_TEST_LIBPQ_MAJOR` and `TAOPQ_TEST_SERVER_MAJOR`.
Both checks are optional locally. Set `TAOPQ_TEST_CONNECTION_STRING` when checking a server.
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

Most compiler jobs enable [explicit text lengths](../doc/Parameter-Type-Conversion.md#explicit-text-lengths) to exercise the undocumented libpq behavior across platforms.
This includes Linux jobs pinned to each supported libpq major and jobs that pick up the runner's installed client.
The [`text_input` integration test](#testing-explicit-text-lengths) checks that ordinary and prepared queries respect the supplied length and retain text semantics.

The following jobs keep the default path on each platform.

* Linux with GCC 14 or Clang 20
* macOS 15 with Apple Clang
* Windows Server 2022 with MSVC

ASan and UBSan enable explicit lengths. TSan, LSan and code coverage use the default path.
The workflows set `TAOPQ_USE_EXPLICIT_TEXT_LENGTHS` at configure time. The CMake presets leave it off by default.

## Investigating clang-cl retry failures

The [Windows clang-cl job](../.github/workflows/windows.yml) runs [`retry_transaction`](Test-Coverage.md#transactions-retries-and-prepared-statements) with `/O2` in the full Release suite.
It then builds the test and its library dependencies in `build/ci-od` with `/Od /DNDEBUG` and runs only that test with verbose output.
The second run uses the same compiler, SDK, PostgreSQL installation and text length setting. It runs even if the optimized suite fails, and either failure fails the job.

To reproduce the comparison, use the workflow's two Release configurations and build `taopq_test_retry_transaction` in each.
With the [test database configured](../doc/Development.md#build-and-test), run `ctest -V -R '^retry_transaction$'` in each build directory in turn.
Compare the counters and pool state before attributing a failure to optimization.

When clang-cl inlines [`retry_transaction_impl()`](../include/tao/pq/connection.hpp), the caller's exception handler can read a stale copy of a local variable updated by the work callback.
[LLVM issue #256723](https://github.com/llvm/llvm-project/issues/256723) includes a standalone reproducer.
On Windows x64, clang-cl 22.1.3 reported zero interrupted commits with `/O2` and one with `/Od` without the workaround.
The same problem affects both direct and pooled callers in optimized probes with clang-cl 22.1.6 and 23.1.3.
For Clang targeting the MSVC ABI, `[[clang::noinline]]` keeps the retry loop and its exception handlers separate from the caller while allowing the compiler to inline the callback.

Before removing the attribute, verify that supported clang-cl versions preserve callback writes without it.
Test both direct and pooled calls with an exception from the work function or commit, including after a retry.
Check the optimized assembly to confirm that the compiler actually inlined the retry loop and that the caller reads the updated value after unwinding.

## Investigating nested exceptions on macOS

With Homebrew GCC 16.2 on arm64 macOS, the dynamic loader can select Apple's libc++ implementation of `std::nested_exception` while libstdc++ handles the original exception.
The [macOS workflow](../.github/workflows/macos.yml) runs GCC in Debug mode because inlining can mask a conflict between libstdc++ and libc++.
The [nested exception test](../test/unit/nested_exception.cpp) checks for a stored cause before rethrowing it. Run it without a database with `ctest --preset dev -R '^nested_exception$'`.

## Test an installation

Use a POSIX shell with `mktemp` and the [build requirements](../doc/Requirements.md).
Run from the repository root. No database server is needed.
Check that `pkg-config --modversion libpq` reports the intended libpq version
(17 or newer). If necessary, [set `PKG_CONFIG_PATH`](../doc/Installation.md#using-pkg-config)
before configuring the consumer.

Install into a fresh directory, then move it **before** configuring the
[standalone consumer](../test/installation/CMakeLists.txt). This catches
references to the original prefix. A fresh consumer build avoids cached
package locations from previous runs.

```sh
(
   set -e
   cmake --preset release
   cmake --build --preset release
   work=$(mktemp -d "$PWD/build/relocate.XXXXXX")
   cmake --install build/release --config Release \
      --prefix "$work/stage"
   mv "$work/stage" "$work/relocated"
   cmake -S test/installation -B "$work/consumer" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$work/relocated" \
      -DTAOPQ_TEST_PKG_CONFIG=ON
   cmake --build "$work/consumer" --config Release --parallel 4
   ctest --test-dir "$work/consumer" -C Release --parallel 4 \
      --output-on-failure --no-tests=error
)
```

Expect `installed_package`, `pkg_config_requires` and `installed_pkg_config`
to pass. The consumer also checks version acceptance and rejection during
configuration. To test isolation from competing server headers, pass
`-DTAOPQ_PG_CONFIG=/path/to/pg_config` to the consumer configure step.
[Linux CI](../.github/workflows/linux.yml) additionally puts a competing
taoPQ installation on the pkg-config search path.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
