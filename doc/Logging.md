# Logging

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

> [!WARNING]
> Install, replace or reset a connection's logger **only between calls**. Use `set_log_handler()` to install a shared `tao::pq::log` and `reset_log_handler()` to disable logging on that connection.
> Changing the registration during a call can destroy a callback while it runs and cause undefined behavior.

Include `<tao/pq.hpp>` and `<iostream>`. This logger reports a failed flush on `connection` without printing SQL or parameter values.

Paired operations have two independent callbacks, `.before` and `.result`.

```cpp
tao::pq::log config;

auto& flush = config.connection.flush;
flush.before = []( const auto& ) { /* about to flush */ };
flush.result = []( const auto&, int status ) {
   if( status < 0 ) {
      std::clog << "Flush failed\n";
   }
};

connection->set_log_handler(
   std::make_shared< const tao::pq::log >( config ) );
```

In the configuration, assign `nullptr` to either member to clear just that callback. Copying an operation copies both callbacks, and `flush = {};` clears both. The example installs a const copy, so further edits to `config` leave the installed callbacks unchanged.

[Connection events](#connection-events) · [Waits](#waiting-for-results) · [Native operations](#native-operations) · [Query parameters](#logging-query-parameters) · [COPY events](#copy-events) · [Failure and cleanup](#failure-and-cleanup-events)

## Installing a logger

```c++
[[nodiscard]] auto log_handler() const noexcept
   -> std::shared_ptr< const pq::log >;
void set_log_handler(
   std::shared_ptr< const pq::log > log ) noexcept;
void reset_log_handler() noexcept;
```

You may change the logger between `send()` and `get_result()` or between calls to a nonblocking attempt's `poll()`.

Each operation borrows the logger owned by the connection. You must leave the registration unchanged until the call returns or unwinds, including during callbacks, parameter conversion and cleanup.
This also applies to calls through transactions, pipelines, COPY transfers and other objects that use the connection.

You may change the [pool-wide logger](Connection-Pool.md#pool-wide-logging) concurrently. Each checkout keeps its own snapshot for creation, reset and borrow events.
The [pool initializer](Connection-Pool.md#initializing-new-connections) can change the connection logger between calls. The borrower keeps that change for the checkout.

Connections and pools take and return `std::shared_ptr<const tao::pq::log>` by value. Passing an lvalue to `set_log_handler()` shares ownership. Passing `std::move(log)` transfers that pointer's ownership and leaves `log` empty. A pointer returned by `log_handler()` keeps the logger alive even after replacement or reset.

### Configuring callbacks

<details class="custom-block details">
<summary>Callback types in <code>log</code></summary>

```c++
template< typename B, typename A >
struct operation
{
   B before;
   A result;
};

template< typename S >
using connection_callback =
   typename connection_callback_traits< S >::type;

template< typename S >
using connection_operation =
   typename connection_operation_traits< S >::type;
```

</details>

For `connection_callback<void(Args...)>`, supply a function taking `const connection&` and then `Args...`.
For `connection_operation<R(Args...)>`, `before` receives those arguments and `result` receives the connection and an `R`. Both callbacks return `void`.

Configure callbacks before installation. You can pass a `std::shared_ptr<tao::pq::log>` directly, but installation shares the object without copying it. Do not edit an installed logger through a retained mutable pointer or reference. To change callbacks, configure a new logger and replace the old one.

Logging callbacks receive const references to the objects they observe. Use `const tao::pq::connection&` or `const auto&` for the connection parameter. The `get_result.result` callback receives a borrowed `const PGresult*` that can be null. Inspect it only during the callback, for example with `PQresultStatus()` or `PQntuples()`. For affected row counts, use [`result::rows_affected()`](Result.md) on the returned result.

The connection invokes callbacks synchronously. Both callbacks of a paired operation use the same logger.

taoPQ catches and discards any exception thrown by an individual logging callback. The database operation continues, later callbacks still run, and database errors reach the caller as usual. This also applies during destructor cleanup. If your application needs to report logging failures, handle them inside the callback.

Operations inside a logging callback can invoke the same callback again before it returns. **Your application must prevent unbounded recursion.**
For example, a shared logger can observe the same event on another connection, and a [pool lifecycle callback](Connection-Pool.md#pool-lifecycle-events) can trigger another event on the same pool.

[Recursive protocol calls](Callbacks.md#callback-reentrancy) on the observed connection, such as `is_busy()` and `try_flush()`, throw `std::logic_error`. Inspect the result supplied to `is_busy.result` or `flush.result`.

## Avoiding ownership cycles

A connection owns its installed logger, and the logger owns its callbacks. If a callback captures the connection's `std::shared_ptr` by value, the connection and logger keep each other alive after the application releases its last reference. For a pooled connection, this also prevents its return to the pool. Capturing the logger's own shared pointer creates a cycle even after the logger is uninstalled.

Use the connection reference supplied to the callback. This also ensures a shared logger reports the connection that triggered the event.

```cpp
auto log = std::make_shared< tao::pq::log >();

log->connection.timeout = []( const tao::pq::connection& c ) {
   std::clog << "Timeout on connection " << &c << '\n';
};

connection->set_log_handler( std::move( log ) );
```

Keep the reference local to the callback. If you need another object that owns the logger, [capture a weak pointer](Connection-Pool.md#pool-wide-logging) and check whether it still exists. Capturing a local shared pointer by reference can leave a dangling reference when the callback outlives that variable.

## Incomplete callback pairs

Even when both callbacks are installed, `.before` does not guarantee a matching `.result`. The result callback reports a returned value, including an error code or a null result. If the operation throws before returning a value, taoPQ skips that result callback.

For `try_get_result()`, a busy check alone produces no `get_result` events. Each native result retrieval, including a response separator, uses the usual callbacks and reports the current time instead of a timeout deadline.

For blocking retrieval, `get_result.before` runs before taoPQ waits for input. If the final polling interval times out, `poll.result` receives that status, then `connection.timeout` and `connection.invalidated` run. The wait throws `timeout_reached` without calling `get_result.result`. If the polling function itself throws, neither `poll.result` nor `get_result.result` runs. An interrupted synchronous command then emits `connection.invalidated` before the exception reaches the caller.

If you use these callbacks for tracing or counting outstanding operations, handle unfinished work when the enclosing call throws. A logging callback that throws does not interrupt the operation.

## Connection Events

<details class="custom-block details">
<summary>Exact callback signatures for <code>log::connection</code></summary>

```c++
struct connection_t
{
   connection_operation< int( const char* name,
                              const char* statement ) >
      send_prepare;
   connection_operation< int( const char* name ) >
      send_describe_prepared;
   connection_operation< int( const char* name ) >
      send_close_prepared;
   connection_operation< int( const char* statement,
                              int n_params,
                              const Oid types[],
                              const char* const values[],
                              const int lengths[],
                              const int formats[] ) >
      send_query;
   connection_operation< int( const char* statement,
                              int n_params,
                              const char* const values[],
                              const int lengths[],
                              const int formats[] ) >
      send_query_prepared;

   connection_callback< void(
      socket_interest interest,
      std::chrono::steady_clock::time_point end ) >
      wait;

   operation< connection_callback< void(
                 socket_interest interest,
                 std::optional< std::chrono::milliseconds > timeout ) >,
              connection_callback< void( socket_interest interest,
                                         poll::status status ) > >
      poll;

   connection_operation< int() > is_busy;
   connection_operation< int() > consume_input;
   connection_operation< int() > flush;
   connection_operation< const PGresult*(
      std::chrono::steady_clock::time_point end ) >
      get_result;
   connection_operation< int() > get_copy_data;
   connection_operation< int( std::size_t bytes ) > put_copy_data;
   connection_operation< int( bool abort ) > put_copy_end;
   connection_operation< int() > cancel;
   connection_operation< int() > set_single_row_mode;
   connection_operation< int( int rows ) > set_chunk_mode;
   connection_operation< int() > enter_pipeline_mode;
   connection_operation< int() > exit_pipeline_mode;
   connection_operation< int() > send_flush_request;
   connection_operation< int() > pipeline_sync;

   connection_callback< void() > timeout;
   connection_callback< void() > invalidated;
   connection_callback< void(
      const pq::notification& notification ) >
      notification;
   connection_callback< void( const pq::notice& ) > notice;

} connection;
```

</details>

All callbacks on `log->connection` return `void` and take a `const tao::pq::connection&` first. The callback tables below list the remaining arguments in order.

### Waiting for results

| Callback | Additional arguments |
|---|---|
| `get_result.before` | `std::chrono::steady_clock::time_point end` |
| `get_result.result` | Borrowed `const PGresult*`, possibly null |
| `wait` | `socket_interest interest`, `std::chrono::steady_clock::time_point end` |
| `poll.before` | `socket_interest interest`, `std::optional< std::chrono::milliseconds > timeout` |
| `poll.result` | `socket_interest interest`, `tao::pq::poll::status status` |

A single `wait` event can be followed by several calls to the [poll callback](Callbacks.md#customizable-poll-callback).
All three hooks receive the same [socket interest](Event-Loop.md#socket-interest). `interest.socket` is the borrowed descriptor. `interest.read` is true and `interest.write` requests an additional check for writable space.

`get_result.before` and `wait` receive the effective deadline for a finite wait and the operation start time for an unlimited wait.
`poll.before` reports an unlimited interval as `std::nullopt`. A finite timeout can produce a zero interval if the deadline has already passed.

`poll.before` receives the next polling interval in milliseconds at callback entry. If the absolute deadline expires during `poll.before`, taoPQ skips polling and `poll.result` and raises `timeout_reached`. Otherwise, taoPQ recalculates the interval from the original deadline before polling. Each retry uses that same deadline.

`log->connection.is_busy.before` receives the connection just before each `PQisBusy` call, including checks while waiting for a query result. `is_busy.result` receives the connection and the raw integer returned by libpq. Zero means the next native result retrieval would not block. See [Checking Status](Session.md#checking-status) for the distinction between readiness and a pending result.

### Native operations

The following `.before` callbacks run just before the corresponding libpq call.
The matching `.result` callback receives the connection and the integer returned by libpq, including a zero on failure.
Neither callback runs if the initial checks reject the operation.
If the absolute deadline expires during a submission's `.before` callback, taoPQ skips the native send and its `.result` callback.

| Operation | libpq call | Additional arguments |
| --- | --- | --- |
| `send_prepare` | `PQsendPrepare` | Statement name and SQL text as `const char*` |
| `send_describe_prepared` | `PQsendDescribePrepared` | Statement name as `const char*` |
| `send_close_prepared` | `PQsendClosePrepared` | Statement name as `const char*` |
| `cancel` | `PQcancelBlocking` during COPY cleanup | None |
| `send_flush_request` | `PQsendFlushRequest` | None |
| `enter_pipeline_mode` | `PQenterPipelineMode` | None |
| `pipeline_sync` | `PQpipelineSync` | None |
| `exit_pipeline_mode` | `PQexitPipelineMode` | None |
| `set_single_row_mode` | `PQsetSingleRowMode` | None |
| `set_chunk_mode` | `PQsetChunkedRowsMode` | Requested row count as `int` |

Public `cancel_handle::cancel()` does not invoke the connection's cancellation callbacks from the dispatching thread.

A successful `send_flush_request.result` means libpq queued a [server flush request](Pipeline.md#pipeline-flush-requests). There is no corresponding result or synchronization marker.
A successful `pipeline_sync.result` means libpq queued a synchronization request. You still need to [consume the marker](Pipeline.md#consuming-synchronization-markers).
Opening a second pipeline, calling `finish()` on a finished pipeline and [consuming a marker before it is due](Pipeline.md#consuming-synchronization-markers) produce no native-operation log events.

When a pending response prevents query submission, prepared statement management or pipeline entry, taoPQ rejects the operation before invoking the corresponding libpq logging callbacks.

`connection.flush.result` receives the native `PQflush` status. A status of `0` means the output buffer is empty, `1` means output remains and `-1` indicates failure.
On a native I/O failure, `flush.result` receives `-1` or `consume_input.result` receives `0` before `connection.invalidated` runs. Repeated cleanup does not emit another invalidation.

A successful `send_prepare.result`, `send_describe_prepared.result` or `send_close_prepared.result` means libpq sent the request. The server's response arrives separately through `get_result.result`. Executing a prepared statement triggers `send_query_prepared`.

A successful `cancel.result` confirms only that libpq dispatched the [cancellation request](Cancellation.md#query-cancellation).
`get_result.result` reports the original command's response. The command can still succeed.

The SQL text and prepared names passed to `.before` callbacks are borrowed. Copy them into a `std::string` to retain them.
Leave [borrowed statement storage](Statement.md#statement-types) unchanged, even if the callback has a mutable reference to it.
This includes `prepared` identifiers passed to [`describe_start()` and `deallocate_start()`](Prepared-Statements.md#nonblocking-prepared-statement-management).

## Logging Query Parameters

**Redact parameter data before logging.** Text logs can include complete strings and binary values encoded as hexadecimal.

After the connection, `send_query.before` and `send_query_prepared.before` receive these arguments in order. **Prepared queries omit the type array** so `values` follows `n_params` directly.

| Argument | Meaning |
|---|---|
| `const char* statement` | SQL text or prepared statement name |
| `int n_params` | Parameter count |
| `const Oid types[]` | Parameter type OIDs for `send_query.before` only |
| `const char* const values[]` | Parameter buffers |
| `const int lengths[]` | Byte lengths for formats that use them |
| `const int formats[]` | Format codes |

Both `.result` callbacks receive the connection and the `int` returned by `PQsendQueryParams` or `PQsendQueryPrepared`. Zero indicates submission failure. Read the server response separately.

The parameter buffers are valid only during the `.before` callback. Check `values[i]` first. A null pointer represents SQL `NULL` regardless of format.
Keep [input lists and borrowed argument buffers](Statement.md#combining-input-lists) alive and unchanged. Resetting a list or overwriting a string in a `.before` callback can change or invalidate data that libpq still needs.

For a non-null value, `formats[i] == 0` indicates a zero-terminated text string. Ignore `lengths[i]` in this case.
By default this includes [string parameters](Parameter-Type-Conversion.md#string-parameters) supplied as character arrays, `char*`, `const char*`, `std::string` or `std::string_view`.
[Byte vectors and spans](Binary-Data.md#binary-parameters) also use text format. Their values contain the complete hexadecimal representation, including the `\x` prefix.

With [explicit text lengths](Parameter-Type-Conversion.md#explicit-text-lengths) enabled, both callbacks receive the actual libpq format `0x10000` for top-level built-in text values, including formatted scalars, chrono values, hexadecimal bytea and array literals.
Read exactly `lengths[i]` bytes as text. The buffer may have no terminator. Format zero can still occur in the same call.

[`binary_parameter`](Binary-Data.md#binary-wire-format) and custom binary-format values use `formats[i] == 1`.
Read exactly `lengths[i]` bytes. The data can contain embedded zeros or lack a terminator.

This callback logs each parameter's position and format or NULL status. It omits the SQL text and parameter values.

```cpp
auto log = std::make_shared< tao::pq::log >();

log->connection.send_query.before = [](
   const tao::pq::connection&, const char*,
   int n, const Oid[], const char* const values[],
   const int[], const int formats[] ) {
   for( int i = 0; i < n; ++i ) {
      std::clog << '$' << ( i + 1 ) << ' ';
      if( values[ i ] == nullptr ) {
         std::clog << "NULL\n";
      }
      else {
         std::clog << ( ( formats[ i ] == 1 )
                           ? "binary\n"
                           : "text\n" );
      }
   }
};

connection->set_log_handler( std::move( log ) );
```

## Server Notice Logging

Set `log->connection.notice` to observe [server notices and warnings](Notifications.md#server-notices-and-warnings) on one connection or across a pool.
The logger borrows both arguments and runs before the notice handler.

```c++
void( const tao::pq::connection&,
      const tao::pq::notice& )
```

## Received Notifications

Set `log->connection.notification` to observe each notification that libpq delivers to the connection. The callback has the following signature.

```c++
void( const tao::pq::connection&,
      const tao::pq::notification& )
```

taoPQ calls the logger once per notification, before the global and per-channel handlers, even when neither handler is registered. An exception from the logger leaves application dispatch unaffected. Copy any channel or payload data you need to keep beyond the callback.

## COPY Events

The COPY `.before` callbacks on `log->connection` receive the connection and the metadata below. They expose no row contents. Each `.result` callback receives the connection and the raw `int` return code from libpq.

| Operation | Additional `.before` argument | `.result` value |
| --- | --- | --- |
| `get_copy_data` | None | Positive byte count, `0` to retry, `-1` at end of data, `-2` on error |
| `put_copy_data` | Requested byte count for this chunk as `std::size_t` | `1` accepted, `0` to retry, `-1` on error |
| `put_copy_end` | A `bool` that is true for abort and false for normal completion | `1` accepted, `0` to retry, `-1` on error |

Each chunk and each retry produces a pair of callbacks. A large write can produce several pairs, while an empty `insert_raw()` produces none. Count bytes written only when `put_copy_data.result` reports `1`. Read counts include rows drained during cleanup. The server's final COPY status is available through `get_result.result`, even when libpq accepted the end marker successfully.

During a [COPY reader logging callback](Bulk-Transfer.md#reader-callbacks), trying to read, parse or cancel the same reader recursively throws `std::logic_error`.
The same applies to inserting, committing or aborting recursively during a [COPY writer callback](Bulk-Transfer.md#writer-callbacks).
Catch the exception inside the callback if you need to observe it.

## Failure and Cleanup Events

<details class="custom-block details">
<summary>Transaction, pipeline and COPY callback declarations</summary>

```c++
struct transaction_t
{
   using callback_t = std::function< void( const transaction& ) >;

   callback_t destructor_rollback_failed;
   callback_t commit_rolled_back;
   callback_t commit_outcome_unknown;
   callback_t commit_cleanup_failed;
   callback_t abandoned;

} transaction;

struct pipeline_t
{
   std::function< void( const pq::pipeline& ) >
      destructor_finish_failed;

} pipeline;

struct table_reader_t
{
   std::function< void( const pq::table_reader& ) >
      destructor_cleanup_failed;

} table_reader;

struct table_writer_t
{
   std::function< void( const pq::table_writer& ) >
      destructor_cleanup_failed;

} table_writer;
```

</details>

Each callback receives a const reference to the object named by its group. For example, `log->pipeline.destructor_finish_failed` receives a `const tao::pq::pipeline&`. Only use the reference during the callback.

### Connection state

| Callback | When it runs |
| --- | --- |
| `connection.timeout` | A wait times out or taoPQ detects absolute expiry during pending work, just before closing the connection. Submission checks emit no timeout event. |
| `connection.invalidated` | taoPQ has closed the connection after an explicit `close()`, transport failure, timeout, interrupted synchronous command, abandoned direct query or database transaction, unfinished attempt or abandoned nonblocking COPY transfer, unexpected nonblocking COPY response, uncertain commit or failed cleanup. |

### Transaction outcomes and cleanup

| Callback | When it runs |
| --- | --- |
| `transaction.commit_rolled_back` | PostgreSQL returns a `ROLLBACK` command tag for `COMMIT`, before `commit()` throws `tao::pq::commit_rolled_back`. |
| `transaction.commit_outcome_unknown` | taoPQ cannot determine the outcome of `COMMIT`, including when an unfinished commit attempt is abandoned before confirmation. |
| `transaction.commit_cleanup_failed` | The outcome is known, but draining the response failed or the connection did not return to idle. |
| `transaction.abandoned` | A transaction or savepoint destructor closes the connection to avoid a blocking rollback. |
| `transaction.destructor_rollback_failed` | An automatic rollback fails. |

### Pipeline, COPY and large object cleanup

| Callback | When it runs |
| --- | --- |
| `pipeline.destructor_finish_failed` | The destructor cannot exit pipeline mode. |
| `table_reader.destructor_cleanup_failed` | Draining unread rows fails or the final COPY response reports a server error. |
| `table_writer.destructor_cleanup_failed` | Automatic COPY abort fails during destruction or while handling a write failure. The original write exception still propagates. |
| `large_object.destructor_close_failed` | The destructor cannot close a [large object descriptor](Large-Object.md#logging). |

Use `std::current_exception()` inside a destructor failure callback to inspect the cleanup exception. If the destructor runs during stack unwinding, the original application exception continues to propagate.

For [transaction abandonment](Transaction.md#transaction-destruction), taoPQ calls `transaction.abandoned` after `connection.invalidated` and before releasing the transaction's connection.
There is no cleanup exception or `destructor_rollback_failed` event for a skipped rollback.
An unfinished start or finish attempt has its own [cleanup rules](Transaction.md#ownership-and-recovery).

For a [top-level commit](Transaction.md#committing-a-transaction), `transaction.commit_outcome_unknown` and `transaction.commit_cleanup_failed` are mutually exclusive.
Both receive a `const tao::pq::transaction&` after `connection.invalidated` and before the transaction releases its connection.
When an unfinished attempt is abandoned, the log event reports abandonment and there may be no associated exception.
For an exception during commit, `std::current_exception()` inside `commit_outcome_unknown` gives you the original cause that taoPQ nests in `transaction_outcome_unknown`.
Inside `commit_cleanup_failed`, it gives you the cleanup exception. The confirmed outcome still determines what the caller sees.
For example, a confirmed commit returns normally. A confirmed rollback triggers `transaction.commit_rolled_back` after `transaction.commit_cleanup_failed`, then throws `tao::pq::commit_rolled_back`.

Invalidation is reported once per connection. A timeout during automatic writer abort emits `connection.timeout`, `connection.invalidated`, then `table_writer.destructor_cleanup_failed`. An explicit [`writer.abort()`](Bulk-Transfer.md#aborting-copy-and-handling-errors) emits the first two events and propagates the timeout to the caller.
A reader or writer that consumes a complete error response can report a cleanup failure while leaving the connection open. Normal connection destruction and pool eviction do not emit `connection.invalidated`.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
