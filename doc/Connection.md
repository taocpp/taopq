# Connection

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A `tao::pq::connection` owns one PostgreSQL session. Use [`create()`](#creating-a-connection) for synchronous setup, [`connect_start()`](#nonblocking-connection-establishment) for an event loop or a [pool](Connection-Pool.md) to reuse sessions.

[Execute a statement](#executing-statements) · [Transactions](#creating-transactions) · [Timeouts](#timeouts) · [Thread safety](#thread-safety) · [Synopsis](#synopsis)

## Creating a Connection

Include `<tao/pq.hpp>`, `<iostream>` and `<string>`. Supply a libpq connection string or URI as `connection_info`.
The database and client must use [UTF-8](#checking-the-encoding).
This example waits for setup and prints the database name.

```c++
const auto connection =
   tao::pq::connection::create( connection_info );

const auto db_name =
   connection->execute( "SELECT current_database()" );
std::cout << db_name.as< std::string >() << '\n';
```

Pass `""` to use libpq defaults, including applicable [environment variables➚](https://www.postgresql.org/docs/current/libpq-envars.html).
For a complete program, see [Run a first query](Installation.md#run-a-first-query).
Keep the [connection alive](#connection-lifetime) throughout each call and [serialize access](#thread-safety) to the session.

- To supply individual settings, use [structured connection parameters](#structured-connection-parameters).
- To limit setup time, [pass a deadline](#connection-establishment-with-a-deadline).
- For input validation and connection errors, see [connection strings](#connection-strings) and [encoding checks](#checking-the-encoding).

## Executing Statements

Use [`connection->execute(statement, args...)`](Statement.md#execute) for a single statement. Pass [parameter values](Statement.md#positional-parameters) separately from the SQL.
This query binds `"Ada"` to `$1` and prints `Hello, Ada`.

```c++
const auto result = connection->execute(
   "SELECT 'Hello, ' || $1", "Ada" );
std::cout << result.as< std::string >() << '\n';
```

Pass [SQL text or a prepared statement identifier](Statement.md#statement-types) followed by zero or more arguments.
The [parameter requirements](Parameter-Type-Conversion.md#checking-parameter-support) depend on whether you supply a dynamic list.
The call uses a temporary direct transaction and waits for a [`result`](Result.md). Use the current transaction's [`execute()`](Transaction.md#statement-execution) inside a transaction.

To reuse a statement on this session, [prepare it once](#reusing-a-statement).
For a table or column name supplied at runtime, [quote the identifier](#quoting-identifiers).
If a wait fails after submission, [check the outcome](#interrupted-synchronous-operations) before repeating a write.

## Creating Transactions

A connection has one current transaction at a time. See [transaction ordering](Transaction.md#transaction-ordering) for nested work and [thread safety](#thread-safety) for exclusive use.

Use `transaction()` to commit several statements together. This example requires permission to create temporary tables.
It creates a temporary table and stores two names in the same transaction.

```c++
const auto tr = connection->transaction();
tr->execute( "CREATE TEMP TABLE readers (name text)" );
tr->execute(
   "INSERT INTO readers (name) VALUES ($1), ($2)",
   "Ada", "Grace" );
tr->commit();
```

After a successful commit, both rows are visible on this session. If `commit()` throws, [check the transaction outcome](Error-Handling.md#transaction-outcomes) before retrying.

## Synopsis

In the reference, `call → result` shows a common call and its return type. Expand a summary for the exact declarations. Member calls use `c` for a connection handle.

### Statements and transactions

| Method | Purpose | Important notes |
|---|---|---|
| [`execute()`](#executing-statements) | Run one statement | Waits for the result |
| [`prepare()`](#reusing-a-statement) | Name a statement for reuse | Local to the session |
| [`direct()`](#creating-a-direct-transaction) | Get a transaction handle | No `BEGIN` |
| [`transaction()`](#creating-a-database-transaction) | Start a transaction | Commit or roll back as a unit |
| [`retry_transaction()`](Transaction.md#retrying-transactions) | Retry a callable | May run more than once |
| [`quote_identifier()`](#quoting-identifiers) | Quote SQL names | Pass each part separately |

### Opening and releasing a session

| Method | Purpose | Important notes |
|---|---|---|
| [`create()`](#opening-a-session) | Open a session | Waits for setup |
| [`connect_start()`](#nonblocking-connection-establishment) | Start connecting | Poll the attempt |
| [`created_at()`](#connection-age) | Get the start time | Includes setup |
| [`close()`](#closing-a-connection) | End the session | Affects all owners |
| [`discard_on_return()`](#discard-on-return) | Prevent pool reuse | Keeps the checkout open |

### Status and session controls

- **Waits and cancellation** · [`set_timeout(duration)`](#timeouts), [`set_deadline(limit)`](#sharing-a-deadline) · [Poll callbacks](Callbacks.md#customizable-poll-callback) · [`make_cancel_handle()`](Cancellation.md) returns a `cancel_handle` for another thread or an event loop.
- **Notifications and logging** · [`listen(channel)`, `notify(channel, payload)`, `unlisten(channel)`](Notifications.md#notification-framework) · [`set_log_handler(log)`](Logging.md)
- **Session state** · [`status()`, `is_open()`, `is_idle()`, `is_busy()`, `transaction_status()`, `pipeline_status()`](Session.md#checking-status). Check state before using [pipelines](Pipeline.md) or [manual I/O](Event-Loop.md#driving-a-query).
- **Native access** · [`underlying_raw_ptr()`](Session.md#underlying-connection-pointer)

## Statement and transaction options

See [statement execution](Statement.md#execute) for the call signature, parameter constraints and failure rules. The tables below omit the connection object.

### Reusing a statement

Use [`prepare(name, sql)`](Prepared-Statements.md) to register SQL on this session. It returns a `prepared` identifier.
Pass the prepared identifier to [`execute()`](Statement.md#prepared-statements), [`describe(id)`](Prepared-Statements.md#describing-prepared-statements) or [`deallocate(id)`](Prepared-Statements.md#preparing-and-deallocating).
For event loops, use [`prepare_start()`, `describe_start()` or `deallocate_start()`](Prepared-Statements.md#nonblocking-prepared-statement-management).

### Creating a "Direct" Transaction

See [`connection::direct()`](Transaction.md#direct-transactions) for the declaration and unread-result rules.

`direct()` returns a `std::shared_ptr<transaction>` without issuing `BEGIN`.
Statements normally run in autocommit mode. `commit()` and `rollback()` finish the handle. They cannot undo already committed statements.
See [manual transaction handling](Transaction.md#manual-transaction-handling) if you issue transaction control SQL yourself.

### Creating a Database Transaction

See [`connection::transaction()`](Transaction.md#creating-transactions) for the overloads and [start failures](Transaction.md#start-failures) for the connection state after an exception.

`transaction()` waits for a [database transaction➚](https://www.postgresql.org/docs/current/tutorial-transactions.html) to start and returns a `std::shared_ptr<transaction>`.
For [nonblocking transaction control](Transaction.md#nonblocking-transaction-control), `transaction_start()` returns a `transaction_attempt` and accepts the same arguments.

| Arguments | Effect |
|---|---|
| `()` | Use both session defaults |
| `(il)` or `(il, am)` | Set the [isolation level➚](https://www.postgresql.org/docs/current/transaction-iso.html) and optionally the access mode |
| `(am)` or `(am, il)` | Set the [access mode➚](https://www.postgresql.org/docs/current/sql-set-transaction.html) and optionally the isolation level |

Omitting `il` selects `isolation_level::default_isolation_level`. Omitting `am` selects `access_mode::default_access_mode`.
On an idle connection, `transaction()` and `transaction_start()` reject an unknown isolation level or access mode with `std::invalid_argument` before sending `START TRANSACTION`.
The connection remains usable.

| Option | Accepted values |
|---|---|
| `isolation_level` | `serializable`, `repeatable_read`, `read_committed`, `read_uncommitted`, `default_isolation_level` |
| `access_mode` | `read_write`, `read_only`, `default_access_mode` |

### Retrying a transaction

Use [`retry_transaction(f, options = {})`](Transaction.md#retrying-transactions) to run a callable in a new transaction and retry serialization failures or deadlocks on this same connection.
An optional [retry deadline](Transaction.md#one-deadline-across-attempts) can temporarily shorten the connection deadline for all attempts, including rollback and backoff.

### Quoting Identifiers

<details class="custom-block details">
<summary><code>c-&gt;quote_identifier(name, parts...) → std::string</code></summary>

```c++
template< text_type T, text_type... Ts >
[[nodiscard]] auto quote_identifier( T&& first,
                                     Ts&&... rest ) const
   -> std::string;
```

</details>

Use `quote_identifier(first, rest...)` on a const or non-const connection for a table, column or other SQL name that is only known at runtime.
Pass each part of a qualified name separately. Continue to bind [values as parameters](Statement.md#positional-parameters).
If callers may access only certain objects, check the names against the permitted set before quoting.

```c++
const auto table =
   connection->quote_identifier( schema_name, table_name );
const auto column =
   connection->quote_identifier( column_name );

const auto result = connection->execute(
   std::format( "SELECT {} FROM {} WHERE id = $1",
                column, table ),
   id );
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

Supply at least one [text argument](Statement.md#text-arguments). Each component must contain **1 to 63 UTF-8 bytes** before quoting.
The limit matches PostgreSQL's [default identifier limit](https://www.postgresql.org/docs/current/sql-syntax-lexical.html#SQL-SYNTAX-IDENTIFIERS). On custom builds, stay within both this limit and the server's `max_identifier_length`.
taoPQ checks all text arguments and lengths before quoting. Invalid arguments, including embedded NULs in string views, throw `std::invalid_argument` without including the supplied names in the message.

The method borrows each input until it returns, including rvalue strings. The returned `std::string` owns its contents and survives the connection.
Quoting uses libpq locally, requires no transaction and sends no SQL. A closed connection raises `tao::pq::connection_error`, and a failure of `PQescapeIdentifier()` raises `tao::pq::error`.
If quoting fails, taoPQ releases all intermediate buffers and leaves the inputs unchanged.

## Connection settings

### Opening a session

`connection::create()` waits for a new session and returns a shared pointer to it.
Pass a [connection string](#connection-strings), [structured parameters](#structured-connection-parameters) or a list of entries. Add a [deadline](#connection-establishment-with-a-deadline) to limit the wait.

<details class="custom-block details">
<summary><code>connection::create(info) → std::shared_ptr&lt;connection&gt;</code></summary>

```c++
template< text_type T >
[[nodiscard]] static auto create( T&& connection_info )
   -> std::shared_ptr< connection >;
[[nodiscard]] static auto create(
   const connection_parameters& parameters )
   -> std::shared_ptr< connection >;
[[nodiscard]] static auto create(
   std::initializer_list< connection_parameters::entry > entries )
   -> std::shared_ptr< connection >;
template< text_type T >
[[nodiscard]] static auto create(
   T&& connection_info,
   const std::chrono::steady_clock::time_point deadline )
   -> std::shared_ptr< connection >;
[[nodiscard]] static auto create(
   const connection_parameters& parameters,
   std::chrono::steady_clock::time_point deadline )
   -> std::shared_ptr< connection >;
[[nodiscard]] static auto create(
   std::initializer_list< connection_parameters::entry > entries,
   std::chrono::steady_clock::time_point deadline )
   -> std::shared_ptr< connection >;
```

</details>

Invalid [text arguments](Statement.md#text-arguments) throw `std::invalid_argument` before connecting.
A failed connection or [encoding check](#checking-the-encoding) throws `tao::pq::connection_error`. Failure releases the new session and returns no handle.
Use [`connect_start()`](#nonblocking-connection-establishment) to drive establishment yourself.

| Input | Accepted argument |
|---|---|
| Connection string or URI | Any [text argument](Statement.md#text-arguments) (`text_type`) |
| [Reusable settings](#structured-connection-parameters) | `const connection_parameters&` |
| [List of settings](#structured-connection-parameters) | `std::initializer_list<connection_parameters::entry>` |

For failures, see [recovery](Error-Handling.md#recovery).

### Connection strings

The string overload passes the [connection string➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-CONNSTRING) to libpq.
The connection string contains parameters and options, such as the server address or database name.
Connection parameters that are not specified in the connection string can also be set via [environment variables➚](https://www.postgresql.org/docs/current/libpq-envars.html).

Connection strings and URIs follow the [text argument rules](Statement.md#text-arguments).
Both `create()` and `connect_start()` borrow strings, arrays and pointers only for the call. Keep that storage alive and unchanged until the call returns.

- A `std::string_view` supplies exactly its specified range. taoPQ copies it for NUL termination.
- A raw pointer supplies only the prefix up to the first NUL. Pass the original array to preserve its bound.
- Invalid text, including an embedded NUL in a literal, throws `std::invalid_argument` before connecting. The validation message omits the connection string.

### Checking the encoding

taoPQ requires [UTF-8](Requirements.md#text-encoding) for both the database (`server_encoding`) and the connection (`client_encoding`).
After libpq connects, taoPQ checks the reported settings without issuing SQL or changing the configuration.
If either setting is missing or differs from `UTF8`, taoPQ closes the connection and throws `tao::pq::connection_error` identifying the setting.

If your client defaults to another encoding, override it in the connection string.

```c++
const auto connection = tao::pq::connection::create(
   "dbname=example client_encoding=UTF8" );
```

This setting cannot change the database encoding. Keep the client encoding at `UTF8` for the lifetime of the connection.

### Structured connection parameters

Pass an initializer list of `connection_parameters::entry` values or start with an empty `connection_parameters` object.
Supply each keyword and value as text, including any spaces, quotes or backslashes.

> [!WARNING]
> Configurations and [connection pools](Connection-Pool.md#creating-connection-pools) can retain credentials in ordinary strings with no guarantee of secure erasure.
> Keep credentials out of logs. Check libpq diagnostics for configuration details before sharing them.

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

const auto connection =
   tao::pq::connection::create( params );
```

#### Building a configuration

<details class="custom-block details">
<summary>connection_parameters construction, add(), empty() and size()</summary>

```c++
// connection_parameters::entry
template< text_type K, text_type V >
entry( K&& keyword, V&& value );

// connection_parameters
connection_parameters() = default;
connection_parameters(
   const std::initializer_list< entry > entries );
connection_parameters( const connection_parameters& ) = default;
connection_parameters( connection_parameters&& ) noexcept
   = default;
auto operator=( connection_parameters other ) noexcept
   -> connection_parameters&;
template< text_type K, text_type V >
void add( K&& keyword, V&& value );
[[nodiscard]] auto empty() const noexcept -> bool;
[[nodiscard]] auto size() const noexcept -> std::size_t;
```

</details>

Use `connection_parameters()` for an empty configuration or pass a `std::initializer_list<entry>` by value to copy its entries in order.

| Operation | Return | Effect |
|---|---|---|
| `entry(keyword, value)` | Constructor | Build one keyword and value pair |
| `add(keyword, value)` | `void` | Append one entry |
| `empty() const noexcept` | `bool` | Test whether there are no entries |
| `size() const noexcept` | `std::size_t` | Count all entries, including duplicates and empty values |

Both `entry` and `add()` take independently deduced forwarding references (`K&&` and `V&&`) constrained by [`text_type`](Statement.md#text-arguments).
Use text even for numbers. Entries copy both arguments, including rvalue strings. A view contributes exactly its supplied range.
An empty keyword or invalid text throws `std::invalid_argument`. Validation messages omit the supplied text.
If `add()` throws, all previous entries remain unchanged.

Copies are independent. Move construction is `noexcept`.
Assignment takes a `connection_parameters` by value and returns `connection_parameters&`.
The assignment operator is `noexcept`, but copying its argument can throw before the call. In that case the destination keeps its original settings.

`connection::create()` borrows the configuration for the call. After it returns, you may change or destroy the configuration.
A [connection pool](Connection-Pool.md#creating-connection-pools) stores its own copy.

#### How libpq applies settings

libpq receives each value separately through [`PQconnectdbParams()` or `PQconnectStartParams()`](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-PQCONNECTDBPARAMS).

* libpq processes pairs in order and ignores empty values. The last nonempty value for a keyword wins. An empty value cannot clear an earlier setting or suppress a default. Both `create( {} )` and `create( "" )` use libpq defaults, including applicable environment variables.
* `dbname` is always a literal database name, even if it contains `=` or starts with `postgresql://`. To supply a URI or connection string, pass it directly to the string overload.
* libpq checks option names and settings when opening a connection. A rejected option raises `tao::pq::connection_error`.

### Connection establishment with a deadline

Pass a `std::chrono::steady_clock::time_point` as the second argument to any `create()` overload.

> [!WARNING]
> `create()` copies the [absolute deadline](#timeouts) onto the connection. Later synchronous operations share the remaining time, even across transactions.
> For a limit on setup alone, call `reset_deadline()` as soon as `create()` returns.

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
const auto c =
   tao::pq::connection::create( connection_info, deadline );
c->execute( "SELECT 1" );
```

The call borrows the connection settings.
An already expired deadline throws `tao::pq::timeout_reached` before the factory validates the connection string or starts connecting. Expiry during establishment releases the unfinished connection and throws the same exception.
Connection and encoding errors still raise `tao::pq::connection_error`.

This synchronous overload drives [nonblocking establishment](#nonblocking-connection-establishment) internally.
One budget covers every host, address and socket wait. libpq ignores `connect_timeout` on this path. Calling `create()` without a deadline keeps libpq's usual synchronous behavior.

Checks are cooperative. DNS resolution and other blocking work in libpq can delay the return beyond the deadline. Consider supplying `hostaddr` alongside `host` to avoid a DNS lookup.
For pooled connections use [checkout with a deadline](Connection-Pool.md#checkout-with-a-deadline).

### Nonblocking connection establishment

<details class="custom-block details">
<summary><code>connection::connect_start(info) → connection_attempt</code></summary>

```c++
template< text_type T >
[[nodiscard]] static auto connect_start( T&& connection_info )
   -> connection_attempt;
[[nodiscard]] static auto connect_start(
   const connection_parameters& parameters )
   -> connection_attempt;
[[nodiscard]] static auto connect_start(
   std::initializer_list< connection_parameters::entry > entries )
   -> connection_attempt;
```

</details>

Use `connection::connect_start()` to drive connection setup from an event loop.
It accepts the same connection strings, URIs and structured parameters as `create()`, including the same NUL checks and literal treatment of a structured `dbname`.
It borrows the inputs only for the call. You can change or destroy them as soon as it returns.

The returned `tao::pq::connection_attempt` owns the unfinished connection.
[Call `poll()` immediately](Event-Loop.md#polling-an-attempt). The first call returns `nullptr` and requests a writable socket.
After each incomplete poll, read `interest()` again. The descriptor can change and the direction can switch between writing and reading.
Follow the [readiness and rearming rules](Event-Loop.md#readiness-and-event-triggering) even when the descriptor stays the same.
The descriptor is borrowed. Never close it yourself or keep it registered after a polling step or abandonment.

#### Driving an attempt

```c++
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() -> std::shared_ptr< connection >;
```

The [example helpers](../example/attempt.hpp) drive the connection with a five-second deadline.
They check the clock before each poll and around each blocking socket wait. The final check discards a connection that finished late.
In an event loop, use readiness and timer callbacks.

```c++
auto open_connection( const std::string& info )
   -> std::shared_ptr< tao::pq::connection >
{
   const auto deadline = PQgetCurrentTimeUSec() + 5'000'000;
   check_deadline( deadline );

   auto attempt =
      tao::pq::connection::connect_start( info );
   auto connection = complete( attempt, deadline );

   check_deadline( deadline );
   return connection;
}
```

#### Completion and ownership

<details class="custom-block details">
<summary>Copy, move and destruction of connection_attempt</summary>

```c++
connection_attempt( const connection_attempt& ) = delete;
connection_attempt( connection_attempt&& ) noexcept = default;
auto operator=( const connection_attempt& )
   -> connection_attempt& = delete;
auto operator=( connection_attempt&& ) noexcept
   -> connection_attempt& = default;
~connection_attempt() = default;
```

</details>

On success, `poll()` returns a fully initialized connection after the same UTF-8 checks as `create()`.
Connection failures throw `tao::pq::connection_error` either immediately from `connect_start()` or later from `poll()`.
If libpq has no valid socket, `interest()` throws `tao::pq::connection_error`.

* A successful or throwing `poll()` consumes the attempt. An exception during initialization releases the native connection.
* Moving an attempt transfers ownership. Destroying it or assigning another attempt over it abandons any pending connection.
* Calling `interest()` or `poll()` on a consumed or moved-from attempt throws `std::logic_error`. Serialize access to each attempt.

#### Deadlines and DNS

[libpq's asynchronous connection functions➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-PQCONNECTSTART) ignore `connect_timeout`. Manage the deadline yourself.
DNS lookups can still block. Supply `hostaddr` to avoid resolving a server name and retain `host` when needed for authentication or certificate verification.
A deadline cannot interrupt blocking work inside libpq. For a pooled connection, use [nonblocking checkout](Connection-Pool.md#nonblocking-checkout) and call `poll()` before the first wait.

## Connection lifetime

Copy a `std::shared_ptr<connection>` to share a session. The connection object is neither copyable nor movable. A shared owner keeps the object alive even after [`close()`](#closing-a-connection).

<details class="custom-block details">
<summary>Copy, move and destruction of connection</summary>

```c++
~connection() = default;
connection( const connection& ) = delete;
connection( connection&& ) = delete;
void operator=( const connection& ) = delete;
void operator=( connection&& ) = delete;
```

</details>

The connection is final, noncopyable and nonmovable. Copy its `std::shared_ptr` to share ownership.
Keep the connection alive [throughout each call](Callbacks.md#lifetime-during-calls), including callbacks. An active transaction retains its connection.
Releasing the last owner closes a standalone connection or [returns a checkout](Connection-Pool.md#ownership-and-return).

### Connection age

```c++
[[nodiscard]] auto created_at() const noexcept
   -> std::chrono::steady_clock::time_point;
```

Both `create()` and `connect_start()` record this timestamp before asking libpq to open the connection.
Its age includes connection establishment and all time spent idle or borrowed. Returning it to a pool leaves the timestamp unchanged.
Use `std::chrono::steady_clock::now() - conn->created_at()` to measure elapsed time.
See [custom pool validation](Connection-Pool.md#custom-validation) for a connection lifetime example.

### Closing a connection

> [!WARNING]
> Remove event registrations before calling `close()`. The borrowed socket and native connection pointer become invalid for every shared owner.
> Results already returned remain usable.

```c++
void close();
```

Call `close()` to abandon the session immediately. It releases the native connection without draining responses, waiting for rollback or dispatching a cancellation request.
The operation affects every shared owner. Repeated calls have no further effect.

Outstanding transactions, pipelines and COPY transfers can be destroyed safely. They cannot continue on the closed connection.
A pool discards the connection when the last owner releases it. To keep using the current checkout but prevent its reuse, use [`discard_on_return()`](#discard-on-return).

Calling `close()` from a prohibited [callback](Callbacks.md#callback-reentrancy) throws `std::logic_error` and leaves the connection unchanged.
An autocommit statement may already have taken effect. See [Recovery](Error-Handling.md#recovery) before deciding whether to repeat it.

### Discard on return

```c++
void discard_on_return() noexcept;
```

Call this method on a borrowed connection to [prevent its reuse](Connection-Pool.md#discard-on-return).
The connection stays usable until its last shared owner releases it.
The mark applies to all shared owners, cannot be undone and is safe to set repeatedly.
For a connection opened directly with `connection::create()`, the call has no effect on its lifetime.

## Thread Safety

Use one thread at a time for each connection. This includes status and metadata queries, callback configuration and access through the native pointer.
You can transfer a connection between threads after synchronizing the handoff. A copied `std::shared_ptr` extends the lifetime of the same connection. It provides no synchronization for database operations.
[Callback guards](Callbacks.md#callback-reentrancy) detect recursive use within a call. They do not synchronize threads.

> [!WARNING]
> Serialize the entire operation, including the interval between `send()` and the final `get_result()`.
> Locking each call separately can let another thread consume your result.

| Object | Access rule |
|---|---|
| Independent connections | Different threads can execute commands concurrently. |
| [Completed result and its views](Result.md#reading-results-across-threads) | Threads can read the same data concurrently. Keep the result behind each view alive and unchanged. |
| Transaction, savepoint, pipeline, COPY reader or writer, large object | Share the underlying connection's exclusive access requirement. |
| [Connection pool](Connection-Pool.md#thread-safety) | Concurrent checkouts and returns are supported. Each checkout still needs exclusive access. |
| [Cancellation handle](Cancellation.md#query-cancellation) | Create it while you have exclusive access to the connection. Another thread can dispatch it while the database thread waits. |
| Connection or cancellation attempt | Synchronize transfers between threads and access each attempt from one thread at a time. |

For concurrent commands use separate connections, as required by [libpq](https://www.postgresql.org/docs/17/libpq-threading.html). Protect any mutable state shared by their callbacks.

## Timeouts

```c++
[[nodiscard]] auto timeout() const noexcept
   -> std::optional< std::chrono::milliseconds >;
void set_timeout(
   const std::chrono::milliseconds timeout ) noexcept;
void reset_timeout() noexcept;
```

By default, taoPQ waits indefinitely for socket readiness. Use `set_timeout()` to limit waits per operation and `set_deadline()` to share an absolute limit across synchronous operations.

```c++
connection->set_timeout( std::chrono::seconds( 5 ) );
connection->execute( "SELECT 1" );
connection->reset_timeout();
```

Here `milliseconds` means `std::chrono::milliseconds`.

| Connection method | Return | Effect |
|---|---|---|
| `set_timeout(duration)` | `void` | Copy a `milliseconds` duration |
| `timeout() const` | `std::optional<milliseconds>` | Return the duration or `std::nullopt` if unset |
| `reset_timeout()` | `void` | Clear only the relative limit |

All three methods are `noexcept`. The [pool equivalents](Connection-Pool.md#operation-timeout) configure future checkouts.
See [Timeouts and deadlines](Timeouts.md) for how to combine client waits with PostgreSQL statement and lock timeouts.

To configure polling on an open connection, call [`set_poll_callback()`](Callbacks.md#customizable-poll-callback).

### Sharing a deadline

```c++
[[nodiscard]] auto deadline() const noexcept
   -> std::optional< std::chrono::steady_clock::time_point >;
void set_deadline( const std::chrono::steady_clock::time_point
                      deadline ) noexcept;
void reset_deadline() noexcept;
```

The absolute deadline persists across statements and transaction boundaries, even after expiry.
Here `time_point` means `std::chrono::steady_clock::time_point`.

| Connection method | Return | Effect |
|---|---|---|
| `set_deadline(limit)` | `void` | Copy a `time_point` |
| `deadline() const` | `std::optional<time_point>` | Return the absolute limit or `std::nullopt` if unset |
| `reset_deadline()` | `void` | Clear the absolute limit, subject to any shared deadline |

All three methods are `noexcept`. They leave the relative timeout unchanged.
During [timed pool initialization](Connection-Pool.md#checkout-with-a-deadline) and [timed retries](Transaction.md#one-deadline-across-attempts), `set_deadline()` cannot extend the shared deadline and `reset_deadline()` restores it.

### Which limit applies

Each synchronous operation snapshots both settings. All socket waits and retries for that operation use the earlier of the absolute deadline and the operation start plus the timeout.
Each blocking result retrieval and each pipeline synchronization marker read starts a new operation. Use [one deadline for a request](Timeouts.md#one-deadline-for-a-request) to limit the entire sequence.

A change from a logger, conversion, notification handler or polling callback is immediately visible through the getters and applies to subsequent operations.
An expired absolute limit prevents [synchronous submission](Timeouts.md#one-deadline-for-a-request), including after parameter conversion. Expiry with work outstanding can close the connection.

Manual `send()`, [nonblocking result retrieval](Transaction.md#nonblocking-result-retrieval) and nonblocking attempts ignore both settings.

### When a wait expires

Zero and negative relative durations request a nonblocking check for each wait in a blocking operation. An operation can still succeed if the socket is ready.
Finite waits use a fixed `std::chrono::steady_clock` deadline. Deadlines beyond the clock's range saturate at `time_point::max()`.
A final polling timeout closes the connection and normally throws `tao::pq::timeout_reached`. During top-level commit, [confirmation determines the outcome](Error-Handling.md#transaction-outcomes).

## Interrupted synchronous operations

Closing the connection cannot tell you whether an autocommit statement took effect. Avoid blindly retrying a write after an interrupted wait.

### Before submission

A failure before submission, such as a parameter conversion exception, leaves any earlier pending command alone.

### While waiting for the response

After successfully submitting a command, `execute()`, `prepare()`, `describe()` and `deallocate()` take responsibility for reading its complete response.
If the wait throws or the response cannot be fully consumed, taoPQ closes the connection and normally propagates the original exception.
This applies to `execute()` through a pool, a connection, a transaction or a savepoint. Any surrounding transaction loses its connection and the pool discards the checkout.

If taoPQ has already received a server error with a valid SQLSTATE for that response, it preserves the server error and its diagnostics despite a subsequent [transport failure](Error-Handling.md#transport-failures).

For a wait you can resume after a polling callback throws, use [separate submission and retrieval](Transaction.md#statement-execution).

### After consuming the response

A fully consumed SQL error or a subsequent result conversion failure does not by itself close the connection.
An SQL error in a database transaction can still require a rollback.

## Related pages

### Statements and session state

**<a name="prepared-statements"></a>[Prepared Statements](Prepared-Statements.md#prepared-statements)**

- <a name="describing-prepared-statements"></a>[Describing Prepared Statements](Prepared-Statements.md#describing-prepared-statements) · <a name="nonblocking-prepared-statement-management"></a>[Nonblocking Prepared Statement Management](Prepared-Statements.md#nonblocking-prepared-statement-management)
- <a name="manually-prepared-statements"></a>[Manually Prepared Statements](Prepared-Statements.md#manually-prepared-statements)

**[Session state and native access](Session.md)**

- <a name="checking-status"></a>[Checking Status](Session.md#checking-status) · <a name="connection-and-server-metadata"></a>[Connection and Server Metadata](Session.md#connection-and-server-metadata) · <a name="ssl-and-tls-attributes"></a>[SSL and TLS Attributes](Session.md#ssl-and-tls-attributes)
- <a name="underlying-connection-pointer"></a>[Underlying Connection Pointer](Session.md#underlying-connection-pointer) · <a name="native-protocol-tracing"></a>[Native protocol tracing](Session.md#native-protocol-tracing)
- <a name="error-messages"></a>[Error Messages](Session.md#error-messages) · <a name="error-verbosity-and-context"></a>[Error verbosity and context](Session.md#error-verbosity-and-context)

### Cancellation and event loops

**<a name="query-cancellation"></a>[Query Cancellation](Cancellation.md#query-cancellation)**

- <a name="nonblocking-query-cancellation"></a>[Nonblocking query cancellation](Cancellation.md#nonblocking-query-cancellation)

**<a name="event-loop"></a>[Event Loop](Event-Loop.md#event-loop)**

- <a name="polling-an-attempt"></a>[Polling an attempt](Event-Loop.md#polling-an-attempt) · <a name="readiness-and-event-triggering"></a>[Readiness and event triggering](Event-Loop.md#readiness-and-event-triggering)
- <a name="one-shot-adapter"></a>[One-shot adapter](Event-Loop.md#one-shot-adapter) · <a name="buffered-data-and-fairness"></a>[Buffered data and fairness](Event-Loop.md#buffered-data-and-fairness) · <a name="multiple-concurrent-operations"></a>[Multiple concurrent operations](Event-Loop.md#multiple-concurrent-operations)
- <a name="driving-a-query"></a>[Driving a query](Event-Loop.md#driving-a-query) · <a name="notifications-and-deadlines"></a>[Notifications and deadlines](Event-Loop.md#notifications-and-deadlines)

### Notifications and callbacks

**[Notices and notifications](Notifications.md)**

- <a name="server-notices-and-warnings"></a>[Server Notices and Warnings](Notifications.md#server-notices-and-warnings) · <a name="notification-framework"></a>[Notification Framework](Notifications.md#notification-framework) · <a name="channel-names"></a>[Channel names](Notifications.md#channel-names)
- <a name="sending-messages"></a>[Sending Messages](Notifications.md#sending-messages) · <a name="receiving-messages"></a>[Receiving Messages](Notifications.md#receiving-messages) · <a name="handling-messages"></a>[Handling Messages](Notifications.md#handling-messages) · <a name="per-channel-handlers"></a>[Per Channel Handlers](Notifications.md#per-channel-handlers)
- <a name="notification-delivery-order"></a>[Notification delivery order](Notifications.md#notification-delivery-order) · <a name="using-a-connection-during-notification-delivery"></a>[Using a connection during notification delivery](Notifications.md#using-a-connection-during-notification-delivery)
- <a name="asynchronous-notifications"></a>[Asynchronous Notifications](Notifications.md#asynchronous-notifications) · <a name="ownership-of-saved-notification-exceptions"></a>[Ownership of saved notification exceptions](Notifications.md#ownership-of-saved-notification-exceptions)

**[Callbacks and reentrancy](Callbacks.md)**

- <a name="callback-getter-ownership"></a>[Callback getter ownership](Callbacks.md#callback-getter-ownership) · <a name="callback-reentrancy"></a>[Callback reentrancy](Callbacks.md#callback-reentrancy)
- [Lifetime during calls](Callbacks.md#lifetime-during-calls) · <a name="customizable-poll-callback"></a>[Customizable `poll()`-callback](Callbacks.md#customizable-poll-callback)

### Logging and diagnostics

**<a name="logging"></a>[Logging](Logging.md#logging)**

- <a name="avoiding-ownership-cycles"></a>[Avoiding ownership cycles](Logging.md#avoiding-ownership-cycles) · <a name="incomplete-callback-pairs"></a>[Incomplete callback pairs](Logging.md#incomplete-callback-pairs)
- <a name="connection-events"></a>[Connection Events](Logging.md#connection-events) · <a name="logging-query-parameters"></a>[Logging Query Parameters](Logging.md#logging-query-parameters)
- <a name="server-notice-logging"></a>[Server Notice Logging](Logging.md#server-notice-logging) · <a name="received-notifications"></a>[Received Notifications](Logging.md#received-notifications) · <a name="copy-events"></a>[COPY Events](Logging.md#copy-events)
- <a name="failure-and-cleanup-events"></a>[Failure and Cleanup Events](Logging.md#failure-and-cleanup-events)

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
