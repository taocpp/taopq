# Session state and native access

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use the [connection](Connection.md) for a single session. A [pool](Connection-Pool.md#session-state) can lend the same session to successive borrowers.
Finish pending work before reuse. An open socket alone cannot establish that the session is ready.

[Check readiness](#checking-status) · [Inspect the server](#connection-and-server-metadata) · [Check TLS](#ssl-and-tls-attributes) · [Read errors](#error-messages) · [Use libpq](#underlying-connection-pointer)

## Checking Status

In the reference, `call → result` shows a common call and its return type. Expand a summary for the exact declarations. Here `c` is a connection handle.

<details class="custom-block details">
<summary>Connection, transaction and pipeline status checks</summary>

```c++
[[nodiscard]] auto status() const noexcept -> connection_status;
[[nodiscard]] auto is_open() const noexcept -> bool;
[[nodiscard]] auto transaction_status() const noexcept
   -> pq::transaction_status;
[[nodiscard]] auto is_idle() const noexcept -> bool;
[[nodiscard]] auto pipeline_status() const noexcept
   -> pq::pipeline_status;
[[nodiscard]] auto is_busy() const -> bool;
```

</details>

These accessors are const. All except `is_busy()` are `noexcept`. They use local libpq state. None sends a probe to the server or guarantees that the next command will succeed.

| Method | Meaning |
|---|---|
| `status()` | libpq's last known connection state, `connection_status::ok` or `bad` |
| `is_open()` | Equivalent to `status() == connection_status::ok` |
| `transaction_status()` | Current command or database transaction state |
| `is_idle()` | Equivalent to `transaction_status() == transaction_status::idle` |
| `pipeline_status()` | Whether pipeline mode is off, on or recovering from an error |
| `is_busy()` | Whether the next native `PQgetResult()` would block waiting for input |

[libpq's transaction states](https://www.postgresql.org/docs/17/libpq-status.html) describe the server session as observed by the client.

* `idle` means the session is outside a database transaction with no active command reported by libpq.
* `active` means a command is in progress. This includes a result ready for retrieval.
* `in_transaction` means the session is between commands in a valid database transaction.
* `error` means a database transaction has failed. Roll back the current savepoint or transaction.
* `unknown` means libpq cannot establish the state, for example after taoPQ closes the connection.

In [pipeline mode](Pipeline.md#pipeline-mode), `pipeline_status::on` means the pipeline is active. After a command fails, `aborted` indicates that PostgreSQL skips subsequent commands up to the synchronization point. Consume the remaining results and sync marker to return to `on`. Exiting pipeline mode returns the status to `off`.
Both `on` and `aborted` require the same [pipeline owner](Pipeline.md#pipeline-ownership) to finish the pipeline.

An idle connection can still retain single-row or chunked mode from a query outside a pipeline.
In that state, `pipeline()` and `enter_pipeline_mode()` throw `std::logic_error` before invoking the native pipeline-entry logging callbacks. [Finish a regular query](Pipeline.md#opening-a-pipeline-after-streaming) on the same connection before retrying.

| Example | `is_open()` | `is_idle()` | `is_busy()` | Next step |
|---|---|---|---|---|
| Fresh connection | true | true | false | Start work |
| Query waiting for input | true | false | true | Wait for input and call `consume_input()`, or let `get_result()` wait |
| Complete result buffered, still unread | true | false | false | Retrieve the result |
| Between statements in a database transaction | true | false | false | Continue through the current transaction |
| SQL error consumed in a database transaction | true | false | false | Roll back |
| Empty pipeline just opened | true | true | false | Queue commands with `send()` |
| Connection invalidated | false | false | — | Obtain another connection |

[Checking readiness](https://www.postgresql.org/docs/17/libpq-async.html) with `is_busy()` can parse buffered data and deliver notices. It does not read the socket. It can throw under the [callback reentrancy rules](Callbacks.md#callback-reentrancy).
A false return can also mean there is no query. Even with a result ready, taoPQ's `get_result()` might need further input to finish reading the response.

These status methods describe libpq's state. For example, `is_busy()` can parse the end of a response after [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) has saved a provisional result.
At that point `transaction_status()` can report `idle` or `in_transaction` while taoPQ still holds the result. Resume retrieval before submitting another command.

An idle session can still have a [direct transaction](Transaction.md#direct-transactions) registered with taoPQ.
Use that object or finish it before starting another transaction on the connection.
The pool applies additional [reuse checks](Connection-Pool.md#reuse-checks). For failure handling, see [Recovery](Error-Handling.md#recovery).

## Connection and Server Metadata

These accessors read [libpq's connection state](https://www.postgresql.org/docs/17/libpq-status.html) without sending SQL or consuming input.
You can inspect a connection while a result is pending. The usual requirement for exclusive access to the connection still applies.

```c++
const auto pid = connection->backend_pid();
const auto database = connection->database();
const bool supports_merge =
   connection->server_version() >= 150000;

const auto zone = connection->parameter_status( "TimeZone" );
if( zone ) {
   std::cout << *zone << '\n';
}
```

### Backend and protocol

<details class="custom-block details">
<summary>Backend ID, server version, protocol version and TLS status</summary>

```c++
[[nodiscard]] auto backend_pid() const noexcept -> int;
[[nodiscard]] auto server_version() const noexcept -> int;
[[nodiscard]] auto protocol_version() const noexcept -> int;
[[nodiscard]] auto ssl_in_use() const noexcept -> bool;
```

</details>

| Accessor | Value on an open connection |
|---|---|
| `backend_pid()` | Process ID of the PostgreSQL backend serving this session |
| `server_version()` | Numeric server version as returned by `PQserverVersion`, for example `170002` for PostgreSQL 17.2 |
| `protocol_version()` | Major version of the negotiated wire protocol, for example `3` |
| `ssl_in_use()` | Whether libpq is using SSL/TLS for this connection |

### Database, endpoint and settings

<details class="custom-block details">
<summary>Database, user, host, port and parameter accessors</summary>

```c++
[[nodiscard]] auto database() const -> std::string;
[[nodiscard]] auto user() const -> std::string;
[[nodiscard]] auto host() const -> std::string;
[[nodiscard]] auto host_address() const -> std::string;
[[nodiscard]] auto port() const -> std::string;
template< text_type T >
[[nodiscard]] auto parameter_status( T&& name ) const
   -> std::optional< std::string >;
```

</details>

| Accessor | Value on an open connection |
|---|---|
| `database()` | Database name |
| `user()` | Connection user name, unchanged by `SET ROLE` |
| `host()` | Host selected by libpq, which can be a host name, address or Unix socket directory |
| `host_address()` | Numeric address of the connected host, empty when unavailable, including for Unix sockets |
| `port()` | Port of the selected endpoint as text, preserving libpq's representation |
| `parameter_status(name)` | Last value reported by the server for this parameter, or `std::nullopt` if unknown |

`parameter_status()` accepts a [text argument](Statement.md#text-arguments). It borrows the name only for the call and copies a string view to obtain a terminating NUL.
Invalid text throws `std::invalid_argument`. Use the spelling reported by PostgreSQL, for example `TimeZone`, `client_encoding` or `application_name`.
Only some settings are reported automatically. Use `SHOW` or `current_setting()` to query other settings.
An engaged optional containing an empty string represents a reported empty value.

All returned strings are owned copies. They remain valid after settings change, the connection closes or a pool checkout ends.
Copying text can throw an allocation exception. If `is_open()` is false, integer accessors return zero, `ssl_in_use()` returns false, string accessors return empty strings and `parameter_status()` returns `std::nullopt` for a valid name.

### SSL and TLS Attributes

<details class="custom-block details">
<summary><code>c-&gt;ssl_attribute(name) → std::optional&lt;std::string&gt;</code></summary>

```c++
template< text_type T >
[[nodiscard]] auto ssl_attribute( T&& name ) const
   -> std::optional< std::string >;
```

</details>

```c++
[[nodiscard]] auto ssl_attribute_names() const
   -> std::vector< std::string >;
```

Use `ssl_in_use()` to check whether the connection uses TLS.
Use `ssl_attribute(name)` for a single value or `ssl_attribute_names()` to discover the names libpq reports for this connection.

```c++
for( const auto& name : connection->ssl_attribute_names() ) {
   if( const auto value =
          connection->ssl_attribute( name ) ) {
      std::cout << name << " = " << *value << '\n';
   }
}
```

Names such as `protocol`, `cipher`, `key_bits` and `library` depend on the [SSL implementation and libpq version](https://www.postgresql.org/docs/17/libpq-status.html#LIBPQ-PQSSLATTRIBUTE).
An unavailable attribute returns `std::nullopt`. The list preserves libpq's order. A closed connection returns an empty list and no values.
The name follows the [text argument rules](Statement.md#text-arguments) and is borrowed only for the call. A string view is copied for NUL termination.
The returned strings own their contents, even after pool return. Invalid text throws `std::invalid_argument` and copying can throw an allocation exception.

## Password encoding

<details class="custom-block details">
<summary><code>c-&gt;password(passwd, user) → std::string</code></summary>

```c++
template< text_type P, text_type U, text_type A = const char* >
[[nodiscard]] auto password( P&& passwd,
                             U&& user,
                             A&& algorithm = "scram-sha-256" )
   -> std::string;
```

</details>

`connection::password(passwd, user, algorithm = "scram-sha-256")` returns an owning `std::string` from libpq's `PQencryptPasswordConn`.
Supply [text arguments](Statement.md#text-arguments). Invalid text throws `std::invalid_argument` without echoing the values. A libpq failure throws `tao::pq::error`.
This operation computes a password representation. It does not change the role's password. Keep the inputs and result out of logs.

## Underlying Connection Pointer

> [!WARNING]
> The pointer is borrowed. Keep the connection alive and open while using it, and never call `PQfinish()` on it.

```c++
[[nodiscard]] auto underlying_raw_ptr() noexcept -> PGconn*;
[[nodiscard]] auto underlying_raw_ptr() const noexcept
   -> const PGconn*;
```

Use taoPQ throughout a [pipeline](Pipeline.md#pipeline-mode). Changing mode, submitting commands or syncs, or reading results directly through libpq bypasses taoPQ's tracking and can leave the two out of sync.
taoPQ enables libpq's nonblocking mode on every connection and relies on it even for synchronous operations.
If native code disables it, restore it with `PQsetnonblocking(ptr, 1)` and check for a zero return value before resuming taoPQ operations.
If restoration fails, close the connection. In blocking mode, libpq can wait for output without invoking taoPQ's polling callback.

taoPQ does not check the mode before each operation. The [connection pool](Connection-Pool.md#reuse-checks) discards connections left in blocking mode on return.

### Native protocol tracing

For low-level protocol debugging, call [libpq's tracing functions](https://www.postgresql.org/docs/17/libpq-control.html#LIBPQ-PQTRACE) directly.
This example uses a dedicated connection and a stream that outlives it. If execution throws, unwinding destroys the connection while the stream is still valid.

```c++
#include <cstdio>
#include <string>

#include <tao/pq.hpp>

void trace_example( const std::string& info )
{
   const auto conn = tao::pq::connection::create( info );
   auto* raw = conn->underlying_raw_ptr();

   PQtrace( raw, stderr );
   PQsetTraceFlags( raw, PQTRACE_SUPPRESS_TIMESTAMPS );
   conn->execute( "SELECT $1", 42 );
   PQuntrace( raw );
}
```

* libpq borrows the `FILE*`. Keep it open until tracing stops or the native connection is destroyed. Reacquire the native pointer after any operation that could close the connection and check for null before calling `PQuntrace()` on cleanup.
* Prefer a dedicated connection. Native tracing can persist across pool checkouts. If tracing a borrowed connection, disable it before returning the checkout on every exit path, including exceptions.
* Set flags after `PQtrace()`. `PQTRACE_REGRESS_MODE` hides some variable fields for test comparisons. Traces can still include SQL, parameters and returned data. Limit access and retention.
* Trace output can block even when the connection uses nonblocking I/O. Use [taoPQ logging](Logging.md#logging) for application-level events.
* **Windows** — libpq and the application must use compatible C runtimes and build flags, including debug/release, threading and static/dynamic linkage. Passing an incompatible `FILE*` can crash the process. Avoid native tracing if compatibility is uncertain.

## Error Messages

`error_message()` copies the current libpq diagnostic, preserving its formatting and any trailing newline.

```c++
[[nodiscard]] auto error_message() const -> std::string;
```

The returned string remains valid across further commands, pool return and connection destruction. Copying can throw an allocation exception.
An existing native connection can still supply a diagnostic when `is_open()` is false. If no diagnostic is available or taoPQ has released the native connection, the result is empty.
After a transport failure, use the exception's `what()` message. The exception owns its diagnostic independently of the closed connection.

### Error verbosity and context

Configure how libpq formats future SQL errors and [server notices](Notifications.md#server-notices-and-warnings) on this connection.

These simplified `tao::pq::connection` signatures use `pq` for `tao::pq`.

<details class="custom-block details">
<summary>Error verbosity and context getters, setters and resets</summary>

```c++
[[nodiscard]] auto error_verbosity() const noexcept
   -> pq::error_verbosity;
void set_error_verbosity( pq::error_verbosity value );
void reset_error_verbosity() noexcept;
[[nodiscard]] auto error_context_visibility() const noexcept
   -> pq::error_context_visibility;
void set_error_context_visibility(
   pq::error_context_visibility value );
void reset_error_context_visibility() noexcept;
```

</details>

For example, include detailed diagnostics and show available context even for notices.

```c++
connection->set_error_verbosity(
   tao::pq::error_verbosity::verbose );
connection->set_error_context_visibility(
   tao::pq::error_context_visibility::always );
```

| `error_verbosity` | Formatted message |
|---|---|
| `terse` | Severity, primary text and position when available |
| `default_verbosity` (default) | Also includes available detail, hint and visible context |
| `verbose` | Includes additional diagnostics such as SQLSTATE and source location |
| `sqlstate` | Severity and SQLSTATE, falling back to terse output if no code is available |

`error_context_visibility::errors` (default) shows available context for errors. Use `always` to include notices and warnings, or `never` to omit context.
Both `terse` and `sqlstate` omit context regardless of this setting.

The settings affect formatted messages such as `sql_error::what()` and `notice::message`. SQLSTATE mapping and structured diagnostics are independent of these settings.
Existing exceptions and notices keep their messages. An invalid enum value throws `std::invalid_argument` and leaves the previous setting intact.

`error_verbosity()` and `error_context_visibility()` report the settings tracked by taoPQ, including after the connection closes.
Calling native libpq setters directly bypasses this tracking.
Use `reset_error_verbosity()` and `reset_error_context_visibility()` to restore the defaults independently.
The [connection pool](Connection-Pool.md#callback-ownership) restores both defaults before the first checkout and on return.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
