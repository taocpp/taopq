# Connection

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

`tao::pq::connection` owns one PostgreSQL session. Choose [`create()`](#creating-a-connection) for a synchronous connection, [`connect_start()`](#nonblocking-connection-establishment) for an event loop or a [pool](Connection-Pool.md) for reuse.
A shared pointer keeps the same session alive. Serialize access, including the time between sending a command and consuming its response.

## Synopsis

The connection is final, noncopyable and nonmovable. Copy its `std::shared_ptr` to share the owner.
Calls below use `c` for a connection object. See [types and conventions](API.md).

| Operation | Return and contract |
|---|---|
| `connection::create(info)`, `create(info, deadline)` | `std::shared_ptr<connection>`. Waits for setup. A [deadline](#connection-establishment-with-a-deadline) also applies to subsequent synchronous operations. |
| `connection::connect_start(info)` | [`connection_attempt`](#nonblocking-connection-establishment). `poll()` returns an empty shared pointer while pending. |
| `c.created_at() const noexcept` | [`steady_clock::time_point`](#connection-age) |
| `c.close()`, `c.discard_on_return() noexcept` | `void`. [Close now](#closing-a-connection) or [prevent pool reuse](#discard-on-return). |
| `c.execute(statement, args...)` | [`result`](Statement.md#execute). Waits for one response. |
| `c.quote_identifier(first, rest...) const` | [`std::string`](#quoting-identifiers). Quotes one or more name components. |
| `c.direct()`, `c.transaction(...)`, `c.transaction_start(...)`, `c.retry_transaction(f, options = {})` | [Select transaction ownership and blocking](#creating-transactions). |
| `c.prepare(name, sql)`, `c.describe(id)`, `c.deallocate(id)` | [Manage session statements](Prepared-Statements.md), including the `_start` variants. |
| `c.status()`, `c.is_open()`, `c.is_idle()`, `c.is_busy()`, `c.transaction_status()`, `c.pipeline_status()` | [Inspect session state](Session.md#checking-status) before using [pipelines](Pipeline.md) or [manual I/O](Event-Loop.md#driving-a-query). |
| `c.make_cancel_handle()` | [`cancel_handle`](Cancellation.md). Dispatch from another thread or an event loop. |
| `c.listen(channel)`, `c.notify(channel, payload)`, `c.unlisten(channel)` | [Notifications and notices](Notifications.md) |
| `c.set_timeout(duration)`, `c.set_deadline(deadline)` | [Configure synchronous waits](#timeouts). See also [poll callbacks](Callbacks.md#customizable-poll-callback). |
| `c.set_log_handler(log)`, `c.underlying_raw_ptr()` | [Logging](Logging.md) and [native access](Session.md#underlying-connection-pointer) |

`info` accepts a [text argument](Statement.md#text-arguments), `const connection_parameters&` or `std::initializer_list<connection_parameters::entry>`.
A deadline uses `std::chrono::steady_clock::time_point`. For errors see [recovery](Error-Handling.md#recovery).

## Creating a Connection

Call `tao::pq::connection::create()` with a connection string, URI or [structured connection parameters](#structured-connection-parameters).

```c++
template< tao::pq::text_type T >
auto tao::pq::connection::create( T&& connection_info )
    -> std::shared_ptr< tao::pq::connection >;
```

The string overload passes the [connection string➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-CONNSTRING) to libpq.
The connection string contains parameters and options, such as the server address or database name.
An empty string uses libpq defaults. Connection strings and URIs follow the [text argument rules](Statement.md#text-arguments).
Both `create()` and `connect_start()` borrow strings, arrays and pointers only for the call. Keep that storage alive and unchanged until the call returns.
A `std::string_view` supplies exactly its specified range. taoPQ copies it for NUL termination.
Invalid text, including an embedded NUL in a literal, throws `std::invalid_argument` before connecting. The validation message omits the connection string.
A raw pointer supplies only the prefix up to the first NUL. Pass the original array to preserve its bound.

Connection parameters that are not specified in the connection string can also be set via [environment variables➚](https://www.postgresql.org/docs/current/libpq-envars.html).

taoPQ requires [UTF-8](Requirements.md#text-encoding) for both the database (`server_encoding`) and the connection (`client_encoding`).
After libpq connects, taoPQ checks the reported settings without issuing SQL or changing the configuration.
If either setting is missing or differs from `UTF8`, taoPQ closes the connection and throws `tao::pq::connection_error` identifying the setting.

If your client defaults to another encoding, override it in the connection string.

```c++
const auto connection = tao::pq::connection::create( "dbname=example client_encoding=UTF8" );
```

This setting cannot change the database encoding. Keep the client encoding at `UTF8` for the lifetime of the connection.

To configure polling on an open connection, call [`set_poll_callback()`](Callbacks.md#customizable-poll-callback).

`create()` returns a `std::shared_ptr<tao::pq::connection>` on success.
Keep the connection alive [throughout each call](Callbacks.md#lifetime-during-calls), including callbacks. An active transaction retains its connection.
Releasing the last owner closes a standalone connection or [returns a checkout](Connection-Pool.md#ownership-and-return).

### Structured connection parameters

Start with an empty `connection_parameters` or an initializer list of `connection_parameters::entry` values. Each entry takes a keyword and value as [text arguments](Statement.md#text-arguments). Supply the original values, including any spaces, quotes or backslashes. libpq receives each value separately through [`PQconnectdbParams()` or `PQconnectStartParams()`](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-PQCONNECTDBPARAMS).

```c++
const auto connection = tao::pq::connection::create( {
   { "host", host },
   { "port", "5432" },
   { "dbname", database },
   { "user", user },
   { "password", password }
} );
```

For conditional settings or reuse, build a `tao::pq::connection_parameters` object. Include `<tao/pq/connection_parameters.hpp>` or `<tao/pq.hpp>`.
A report that must run on a standby can ask libpq to select a suitable host from a configured host list.

```c++
tao::pq::connection_parameters params = {
   { "host", hosts },
   { "dbname", database },
   { "application_name", "report worker" }
};
if( require_standby ) {
   params.add( "target_session_attrs", "standby" );
}
const auto connection = tao::pq::connection::create( params );
```

* Keywords and values follow the [text argument rules](Statement.md#text-arguments). Use text even for numbers. Each entry copies both arguments, including rvalue strings. A view contributes exactly its supplied range.
* An empty keyword or invalid text throws `std::invalid_argument`. Validation messages omit the supplied text. If `add()` throws, all previous entries remain unchanged.
* `add()` appends a pair. `size()` counts every pair, including duplicates and empty values. `empty()` tests whether there are any pairs.
* libpq processes pairs in order and ignores empty values. The last nonempty value for a keyword wins. An empty value cannot clear an earlier setting or suppress a default. Both `create( {} )` and `create( "" )` use libpq defaults, including applicable environment variables.
* `dbname` is always a literal database name, even if it contains `=` or starts with `postgresql://`. To supply a URI or connection string, pass it directly to the string overload.
* libpq checks option names and settings when opening a connection. A rejected option raises `tao::pq::connection_error`. Diagnostics from libpq might include configuration details.

Configurations can be copied and moved. Copies are independent. If copy assignment fails, the destination keeps its original settings.
`connection::create()` borrows the configuration for the call. After it returns, you may change or destroy the configuration.
A [connection pool](Connection-Pool.md#creating-connection-pools) stores its own copy. Both configurations and pools can retain credentials in ordinary strings with no guarantee of secure erasure.

### Connection establishment with a deadline

Pass a `std::chrono::steady_clock::time_point` as the second argument to any `create()` overload.
The call borrows the connection settings and copies the deadline. The returned connection retains that [absolute deadline](#timeouts).

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
const auto c = tao::pq::connection::create( connection_info, deadline );
c->execute( "SELECT 1" );
```

For a limit on establishment alone, call `c->reset_deadline()` after creation.
An already expired deadline throws `tao::pq::timeout_reached` before the factory validates the connection string or starts connecting. Expiry during establishment releases the unfinished connection and throws the same exception.
Connection and encoding errors still raise `tao::pq::connection_error`.

This synchronous overload drives [nonblocking establishment](#nonblocking-connection-establishment) internally.
One budget covers every host, address and socket wait. libpq ignores `connect_timeout` on this path. Calling `create()` without a deadline keeps libpq's usual synchronous behavior.
Checks are cooperative. DNS resolution and other blocking work in libpq can delay the return beyond the deadline. Consider supplying `hostaddr` alongside `host` to avoid a DNS lookup.
For pooled connections use [checkout with a deadline](Connection-Pool.md#checkout-with-a-deadline).

### Nonblocking connection establishment

Use `connection::connect_start()` to drive connection setup from an event loop.
It accepts the same connection strings, URIs and structured parameters as `create()`, including the same NUL checks and literal treatment of a structured `dbname`.
It borrows the inputs only for the call. You can change or destroy them as soon as it returns.

The returned `tao::pq::connection_attempt` owns the unfinished connection.
[Call `poll()` immediately](Event-Loop.md#polling-an-attempt). The first call returns `nullptr` and requests a writable socket.
After each incomplete poll, read `interest()` again. The descriptor can change and the direction can switch between writing and reading.
Follow the [readiness and rearming rules](Event-Loop.md#readiness-and-event-triggering) even when the descriptor stays the same.
The descriptor is borrowed. Never close it yourself or keep it registered after a polling step or abandonment.

The [example helpers](../example/attempt.hpp) drive the connection with a five-second deadline.
They check the clock before each poll and around each blocking socket wait. The final check discards a connection that finished late.
In an event loop, use readiness and timer callbacks.

```c++
auto open_connection( const std::string& info ) -> std::shared_ptr< tao::pq::connection >
{
   const auto deadline = PQgetCurrentTimeUSec() + 5'000'000;
   check_deadline( deadline );
   auto connection = complete( tao::pq::connection::connect_start( info ), deadline );
   check_deadline( deadline );
   return connection;
}
```

On success, `poll()` returns a fully initialized connection after the same UTF-8 checks as `create()`.
Connection failures throw `tao::pq::connection_error` either immediately from `connect_start()` or later from `poll()`.
If libpq has no valid socket, `interest()` throws `tao::pq::connection_error`.

* A successful or throwing `poll()` consumes the attempt. An exception during initialization releases the native connection.
* Moving an attempt transfers ownership. Destroying it or assigning another attempt over it abandons any pending connection.
* Calling `interest()` or `poll()` on a consumed or moved-from attempt throws `std::logic_error`. Serialize access to each attempt.

[libpq's asynchronous connection functions➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-PQCONNECTSTART) ignore `connect_timeout`. Manage the deadline yourself.
DNS lookups can still block. Supply `hostaddr` to avoid resolving a server name and retain `host` when needed for authentication or certificate verification.
A deadline cannot interrupt blocking work inside libpq. For a pooled connection, use [nonblocking checkout](Connection-Pool.md#nonblocking-checkout) and call `poll()` before the first wait.

### Connection age

```c++
auto tao::pq::connection::created_at() const noexcept -> std::chrono::steady_clock::time_point;
```

Both `create()` and `connect_start()` record this timestamp before asking libpq to open the connection.
Its age includes connection establishment and all time spent idle or borrowed. Returning it to a pool leaves the timestamp unchanged.
Use `std::chrono::steady_clock::now() - conn->created_at()` to measure elapsed time.
See [custom pool validation](Connection-Pool.md#custom-validation) for a connection lifetime example.

### Closing a connection

```c++
void tao::pq::connection::close();
```

**Remove event registrations before closing the session.** The borrowed socket and native connection pointer become invalid. Results already returned remain usable.

Call `close()` to abandon the session immediately. It releases the native connection without draining responses, waiting for rollback or dispatching a cancellation request.
The operation affects every shared owner. Repeated calls have no further effect.

Outstanding transactions, pipelines and COPY transfers can be destroyed safely. They cannot continue on the closed connection.
A pool discards the connection when the last owner releases it. To keep using the current checkout but prevent its reuse, use [`discard_on_return()`](#discard-on-return).
Calling `close()` from a prohibited [callback](Callbacks.md#callback-reentrancy) throws `std::logic_error` and leaves the connection unchanged.
An autocommit statement may already have taken effect. See [Recovery](Error-Handling.md#recovery) before deciding whether to repeat it.

### Discard on return

```c++
void tao::pq::connection::discard_on_return() noexcept;
```

Call this method on a borrowed connection to [prevent its reuse](Connection-Pool.md#discard-on-return).
The connection stays usable until its last shared owner releases it.
The mark applies to all shared owners, cannot be undone and is safe to set repeatedly.
For a connection opened directly with `connection::create()`, the call has no effect on its lifetime.

## Creating Transactions

A connection has one current transaction at a time. See [transaction ordering](Transaction.md#transaction-ordering) for nested work and [thread safety](#thread-safety) for exclusive use.

### Creating a "Direct" Transaction

`direct()` returns a `std::shared_ptr<transaction>` without issuing `BEGIN`.
Statements normally run in autocommit mode. `commit()` and `rollback()` finish the handle. They cannot undo already committed statements.
See [manual transaction handling](Transaction.md#manual-transaction-handling) if you issue transaction control SQL yourself.

### Creating a Database Transaction

For [nonblocking transaction control](Transaction.md#nonblocking-transaction-control), use `transaction_start()` with the same options.

`transaction()` starts a [database transaction➚](https://www.postgresql.org/docs/current/tutorial-transactions.html).

```c++
auto tao::pq::connection::transaction()
    -> std::shared_ptr< tao::pq::transaction >;

auto tao::pq::connection::transaction( const tao::pq::isolation_level il,
                                       const tao::pq::access_mode am = tao::pq::access_mode::default_access_mode )
    -> std::shared_ptr< tao::pq::transaction >;

auto tao::pq::connection::transaction( const tao::pq::access_mode am,
                                       const tao::pq::isolation_level il = tao::pq::isolation_level::default_isolation_level )
    -> std::shared_ptr< tao::pq::transaction >;
```

`isolation_level` accepts `serializable`, `repeatable_read`, `read_committed`, `read_uncommitted` or `default_isolation_level`.
`access_mode` accepts `read_write`, `read_only` or `default_access_mode`.
You can supply just the [isolation level➚](https://www.postgresql.org/docs/current/transaction-iso.html), just the [access mode➚](https://www.postgresql.org/docs/current/sql-set-transaction.html) or both in either order.
Each default uses the session setting.
On an idle connection, `transaction()` and `transaction_start()` reject an unknown isolation level or access mode with `std::invalid_argument` before sending `START TRANSACTION`.
The connection remains usable.

Use [`retry_transaction()`](Transaction.md#retrying-transactions) to run a callable in a new transaction and retry serialization failures or deadlocks on this same connection.
An optional [retry deadline](Transaction.md#one-deadline-across-attempts) can temporarily shorten the connection deadline for all attempts, including rollback and backoff.

## Executing Statements

`connection::execute(statement, args...)` uses a temporary direct transaction. Use the current transaction's [`execute()`](Transaction.md#statement-execution) inside a transaction.

## Quoting Identifiers

Use `quote_identifier()` for a table, column or other SQL name that is only known at runtime.
Pass each part of a qualified name separately. Continue to bind [values as parameters](Statement.md#positional-parameters).

```c++
const auto table = connection->quote_identifier( schema_name, table_name );
const auto column = connection->quote_identifier( column_name );
const auto result = connection->execute(
   std::format( "SELECT {} FROM {} WHERE id = $1", column, table ), id );
```

Each argument is one original name. taoPQ preserves case, doubles embedded double quotes, surrounds each name with double quotes and joins the parts with dots.

| Call | SQL text returned |
|---|---|
| `quote_identifier( "select" )` | `"select"` |
| `quote_identifier( "public", "My Table" )` | `"public"."My Table"` |
| `quote_identifier( "public.My Table" )` | `"public.My Table"` |
| `quote_identifier( R"(Some "Name")" )` | `"Some ""Name"""` |
| `quote_identifier( "t", "*" )` | `"t"."*"` |

For a wildcard, write `std::format( "{}.*", connection->quote_identifier( alias ) )`.
If callers may access only certain objects, check the names against the permitted set before quoting.

Supply at least one [text argument](Statement.md#text-arguments). Each component must contain **1 to 63 UTF-8 bytes** before quoting.
The limit matches PostgreSQL's [default identifier limit](https://www.postgresql.org/docs/current/sql-syntax-lexical.html#SQL-SYNTAX-IDENTIFIERS). On custom builds, stay within both this limit and the server's `max_identifier_length`.
taoPQ checks all text arguments and lengths before quoting. Invalid arguments, including embedded NULs in string views, throw `std::invalid_argument` without including the supplied names in the message.

The method borrows each input until it returns, including rvalue strings. The returned `std::string` owns its contents and survives the connection.
Quoting uses libpq locally, requires no transaction and sends no SQL. A closed connection raises `tao::pq::connection_error`, and a failure of `PQescapeIdentifier()` raises `tao::pq::error`.
If quoting fails, taoPQ releases all intermediate buffers and leaves the inputs unchanged.

## Thread Safety

Use one thread at a time for each connection. This includes status and metadata queries, callback configuration and access through the native pointer.
You can transfer a connection between threads after synchronizing the handoff. A copied `std::shared_ptr` extends the lifetime of the same connection. It provides no synchronization for database operations.

| Object | Access rule |
|---|---|
| Independent connections | Different threads can execute commands concurrently. |
| Transaction, savepoint, pipeline, COPY reader or writer, large object | Share the underlying connection's exclusive access requirement. |
| [Connection pool](Connection-Pool.md#thread-safety) | Concurrent checkouts and returns are supported. Each checkout still needs exclusive access. |
| [Cancellation handle](Cancellation.md#query-cancellation) | Create it while you have exclusive access to the connection. Another thread can dispatch it while the database thread waits. |
| Connection or cancellation attempt | Synchronize transfers between threads and access each attempt from one thread at a time. |

Coordinate the whole operation, including the interval between `send()` and the final `get_result()`. Locking each call separately can allow another thread to consume your result.
[Callback guards](Callbacks.md#callback-reentrancy) detect recursive use within a call. They do not synchronize threads.
For concurrent commands use separate connections, as required by [libpq](https://www.postgresql.org/docs/17/libpq-threading.html). Protect any mutable state shared by their callbacks.

## Timeouts

See [Timeouts and deadlines](Timeouts.md) for how to combine client waits with PostgreSQL statement and lock timeouts.

Both `connection::timeout()` and `connection_pool::timeout()` return a copy of the relative timeout in milliseconds, or `std::nullopt` when unset.
By default, taoPQ waits indefinitely for socket readiness. Use `set_timeout()` to limit waits per operation and `set_deadline()` to share an absolute limit across synchronous operations.

```c++
connection->set_timeout( std::chrono::seconds( 5 ) );
connection->execute( "SELECT 1" );
connection->reset_timeout();
```

`set_deadline()` copies a `std::chrono::steady_clock::time_point`. The setting persists across statements and transaction boundaries, even after expiry.
`deadline()` returns a copy of the configured limit or `std::nullopt` by default. It excludes the relative timeout.
`reset_deadline()` clears only the absolute limit. `reset_timeout()` clears only the relative limit. These accessors and setters never throw.
During [timed pool initialization](Connection-Pool.md#checkout-with-a-deadline) and [timed retries](Transaction.md#one-deadline-across-attempts), the shared deadline limits what a callback can set or reset.

Each synchronous operation snapshots both settings. All socket waits and retries for that operation use the earlier of the absolute deadline and the operation start plus the timeout.
Each blocking result retrieval and each pipeline synchronization marker read starts a new operation. Use [one deadline for a request](Timeouts.md#one-deadline-for-a-request) to limit the entire sequence.
A change from a logger, conversion, notification handler or polling callback is immediately visible through the getters and applies to subsequent operations.
An expired absolute limit prevents [synchronous submission](Timeouts.md#one-deadline-for-a-request), including after parameter conversion. Expiry with work outstanding can close the connection.

Manual `send()`, [nonblocking result retrieval](Transaction.md#nonblocking-result-retrieval) and nonblocking attempts ignore both settings.

Zero and negative relative durations request a nonblocking check for each wait in a blocking operation. An operation can still succeed if the socket is ready.
Finite waits use a fixed `std::chrono::steady_clock` deadline. Deadlines beyond the clock's range saturate at `time_point::max()`.
A final polling timeout closes the connection and normally throws `tao::pq::timeout_reached`. During top-level commit, [confirmation determines the outcome](Error-Handling.md#transaction-outcomes).

## Interrupted synchronous operations

After successfully submitting a command, `execute()`, `prepare()`, `describe()` and `deallocate()` take responsibility for reading its complete response.
If the wait throws or the response cannot be fully consumed, taoPQ closes the connection and normally propagates the original exception.
If taoPQ has already received a server error with a valid SQLSTATE for that response, it preserves the server error and its diagnostics despite a subsequent [transport failure](Error-Handling.md#transport-failures).
This applies to `execute()` through a pool, a connection, a transaction or a savepoint. Any surrounding transaction loses its connection and the pool discards the checkout.

A failure before submission, such as a parameter conversion exception, leaves any earlier pending command alone.
A fully consumed SQL error or a subsequent result conversion failure does not by itself close the connection.
An SQL error in a database transaction can still require a rollback.

Closing the connection cannot tell you whether an autocommit statement took effect. Avoid blindly retrying a write after an interrupted wait.
For a wait you can resume after a polling callback throws, use [separate submission and retrieval](Transaction.md#statement-execution).

## Related pages

| Chapter | Topics |
|---|---|
| <a name="prepared-statements"></a>[Prepared Statements](Prepared-Statements.md#prepared-statements) | <a name="describing-prepared-statements"></a>[Describing Prepared Statements](Prepared-Statements.md#describing-prepared-statements) · <a name="nonblocking-prepared-statement-management"></a>[Nonblocking Prepared Statement Management](Prepared-Statements.md#nonblocking-prepared-statement-management) · <a name="manually-prepared-statements"></a>[Manually Prepared Statements](Prepared-Statements.md#manually-prepared-statements) |
| <a name="query-cancellation"></a>[Query Cancellation](Cancellation.md#query-cancellation) | <a name="nonblocking-query-cancellation"></a>[Nonblocking query cancellation](Cancellation.md#nonblocking-query-cancellation) |
| [Notices and notifications](Notifications.md) | <a name="server-notices-and-warnings"></a>[Server Notices and Warnings](Notifications.md#server-notices-and-warnings) · <a name="notification-framework"></a>[Notification Framework](Notifications.md#notification-framework) · <a name="channel-names"></a>[Channel names](Notifications.md#channel-names) · <a name="sending-messages"></a>[Sending Messages](Notifications.md#sending-messages) · <a name="receiving-messages"></a>[Receiving Messages](Notifications.md#receiving-messages) · <a name="handling-messages"></a>[Handling Messages](Notifications.md#handling-messages) · <a name="per-channel-handlers"></a>[Per Channel Handlers](Notifications.md#per-channel-handlers) · <a name="notification-delivery-order"></a>[Notification delivery order](Notifications.md#notification-delivery-order) · <a name="using-a-connection-during-notification-delivery"></a>[Using a connection during notification delivery](Notifications.md#using-a-connection-during-notification-delivery) · <a name="asynchronous-notifications"></a>[Asynchronous Notifications](Notifications.md#asynchronous-notifications) · <a name="ownership-of-saved-notification-exceptions"></a>[Ownership of saved notification exceptions](Notifications.md#ownership-of-saved-notification-exceptions) |
| <a name="event-loop"></a>[Event Loop](Event-Loop.md#event-loop) | <a name="polling-an-attempt"></a>[Polling an attempt](Event-Loop.md#polling-an-attempt) · <a name="readiness-and-event-triggering"></a>[Readiness and event triggering](Event-Loop.md#readiness-and-event-triggering) · <a name="one-shot-adapter"></a>[One-shot adapter](Event-Loop.md#one-shot-adapter) · <a name="buffered-data-and-fairness"></a>[Buffered data and fairness](Event-Loop.md#buffered-data-and-fairness) · <a name="multiple-concurrent-operations"></a>[Multiple concurrent operations](Event-Loop.md#multiple-concurrent-operations) · <a name="driving-a-query"></a>[Driving a query](Event-Loop.md#driving-a-query) · <a name="notifications-and-deadlines"></a>[Notifications and deadlines](Event-Loop.md#notifications-and-deadlines) |
| [Callbacks and reentrancy](Callbacks.md) | <a name="callback-getter-ownership"></a>[Callback getter ownership](Callbacks.md#callback-getter-ownership) · <a name="callback-reentrancy"></a>[Callback reentrancy](Callbacks.md#callback-reentrancy) · [Lifetime during calls](Callbacks.md#lifetime-during-calls) · <a name="customizable-poll-callback"></a>[Customizable `poll()`-callback](Callbacks.md#customizable-poll-callback) |
| <a name="logging"></a>[Logging](Logging.md#logging) | <a name="avoiding-ownership-cycles"></a>[Avoiding ownership cycles](Logging.md#avoiding-ownership-cycles) · <a name="incomplete-callback-pairs"></a>[Incomplete callback pairs](Logging.md#incomplete-callback-pairs) · <a name="connection-events"></a>[Connection Events](Logging.md#connection-events) · <a name="logging-query-parameters"></a>[Logging Query Parameters](Logging.md#logging-query-parameters) · <a name="server-notice-logging"></a>[Server Notice Logging](Logging.md#server-notice-logging) · <a name="received-notifications"></a>[Received Notifications](Logging.md#received-notifications) · <a name="copy-events"></a>[COPY Events](Logging.md#copy-events) · <a name="failure-and-cleanup-events"></a>[Failure and Cleanup Events](Logging.md#failure-and-cleanup-events) |
| [Session state and native access](Session.md) | <a name="checking-status"></a>[Checking Status](Session.md#checking-status) · <a name="connection-and-server-metadata"></a>[Connection and Server Metadata](Session.md#connection-and-server-metadata) · <a name="ssl-and-tls-attributes"></a>[SSL and TLS Attributes](Session.md#ssl-and-tls-attributes) · <a name="underlying-connection-pointer"></a>[Underlying Connection Pointer](Session.md#underlying-connection-pointer) · <a name="native-protocol-tracing"></a>[Native protocol tracing](Session.md#native-protocol-tracing) · <a name="error-messages"></a>[Error Messages](Session.md#error-messages) · <a name="error-verbosity-and-context"></a>[Error verbosity and context](Session.md#error-verbosity-and-context) |

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
