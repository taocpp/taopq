# Connection Pool

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use `tao::pq::connection_pool` to reuse sessions across independent requests.
Include `<tao/pq.hpp>`, `<iostream>` and `<string>`. Supply a [connection string or URI](Connection.md#connection-strings) as `connection_info`.

```c++
const auto pool = tao::pq::connection_pool::create(
   connection_info, { .max_connections = 4 } );

const auto result =
   pool->execute( "SELECT current_database()" );
std::cout << result.as< std::string >() << '\n';
```

This prints the database name. The pool opens its first connection on demand and can manage up to four.
By default, checking out a valid idle connection requires no database round trip.

> [!WARNING]
> The default policy preserves [session state](#session-state). A later borrower can inherit a changed role or search path.
> Use separate pools for different security contexts. To reset and reinitialize sessions before reuse, configure [`session_reset::discard_all`](#resetting-sessions-on-checkout).

[Run a statement](#executing-statements) · [Keep one session](#borrowing-connections) · [Set limits](#connection-limits) · [Synopsis](#synopsis)

## Synopsis

In the reference, `call → result` shows a common call and its return type. Expand a summary for the exact declarations. Here `pool` is a shared pointer to a pool.

### Using a pool

| Method | Purpose | Important notes |
|---|---|---|
| [`create()`](#creating-connection-pools) | Configure a pool | Opens no connections |
| [`execute()`](#executing-statements) | Run one statement | Borrows for this call |
| [`connection()`](#borrowing-connections) | Keep one session | Optional [deadline](#checkout-with-a-deadline) |
| [`retry_transaction()`](#retrying-a-transaction) | Retry a unit of work | New checkout per attempt |

If all slots are occupied and no idle session qualifies, ordinary checkout throws [`pool_exhausted`](#connection-limits) immediately.

### Controlling checkout and capacity

| Method | Purpose | Important notes |
|---|---|---|
| [`connection_start()`](#nonblocking-checkout) | Drive socket waits | Poll immediately |
| [`try_borrow()`](#application-managed-creation) | Borrow only if idle | Requires `preserve` |
| [`add_connection()`](#adding-an-idle-connection) | Open one idle session | `false` if no room |
| [`erase_invalid()`](#cleanup) | Check idle sessions | Leaves borrowers alone |

- **Session policy** · [Options](#pool-options) · [Initialization](#initializing-new-connections) · [Reset](#resetting-sessions-on-checkout) · [Validation](#custom-validation)
- **Monitoring** · [`empty()`, `size()`, `borrowed()`, `statistics()`](#pool-statistics) · [`snapshot()`](#idle-connection-ages) · [Maintenance notifications](#maintenance-notifications)
- **Checkout defaults** · [`timeout()`](#operation-timeout) · [`poll_callback()`](#customizable-poll-callback) · [`log_handler()`](#pool-wide-logging)

## Executing Statements

<details class="custom-block details">
<summary><code>pool-&gt;execute(statement, args...) → result</code></summary>

```c++
template< statement_type S, typename... As >
   requires internal::statement_parameters< As... >
auto execute( S&& statement, As&&... as ) -> result;
```

</details>

Use `pool->execute(statement, args...)` for one independent statement. It [borrows a connection](#borrowing-connections), waits for a [`result`](Result.md) and releases its owner after execution.
Pass [SQL or a prepared identifier](Statement.md#statement-types) followed by zero or more [parameters](Statement.md#positional-parameters).
The [parameter requirements](Parameter-Type-Conversion.md#checking-parameter-support) depend on whether you supply a dynamic list.

See [statement submission](Transaction.md#statement-submission) and [statement outcomes](Transaction.md#statement-outcomes) for exceptions after checkout. A failed checkout sends no application statement.

`connection_pool::execute()` validates SQL and copies SQL [string views](Statement.md#string-views) before checkout.
It borrows parameter arguments during checkout and converts them only after the transaction checks succeed.
Keep [borrowed SQL text](Statement.md#statement-types), [prepared statement identifiers](Statement.md#prepared-statements) and [dynamic parameter lists](Statement.md#dynamic-parameters) alive and unchanged throughout the call, including during initialization and validation.

A prepared name resolves on whichever session the pool lends for that call. Use [initialization](#initializing-new-connections) to provide the same definition on every session, or borrow a single connection for both preparation and execution.
A missing name raises `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`). This `execute()` call never retries on a different session.

### Retrying a transaction

For a replayable unit of work, [`pool->retry_transaction(f, options = {})`](Transaction.md#retrying-transactions) borrows a connection for each attempt and releases it before the retry callback.
With a [retry deadline](Transaction.md#one-deadline-across-attempts), every attempt passes the same time point to [checkout](#checkout-with-a-deadline). Time spent in the retry callback counts even while no connection is borrowed.
The next attempt can use a different session. The usual [validation rules](#custom-validation) apply. If checkout throws, `retry_transaction()` propagates the exception without retrying.

## Borrowing Connections

<details class="custom-block details">
<summary><code>pool-&gt;connection() → std::shared_ptr&lt;connection&gt;</code></summary>

```c++
[[nodiscard]] auto connection()
   -> std::shared_ptr< pq::connection >;
[[nodiscard]] auto connection(
   std::chrono::steady_clock::time_point deadline )
   -> std::shared_ptr< pq::connection >;
```

</details>

Pass an absolute [checkout deadline](#checkout-with-a-deadline) to bound the wait for this call.

Use `pool->connection()` when several operations must share a session. It returns a `std::shared_ptr<connection>` for exclusive use by the borrower.
A transaction retains its connection, so you can borrow and start a transaction in one expression.

```c++
const auto tr = pool->connection()->transaction();
tr->execute( "SET LOCAL search_path TO pg_catalog" );
// Further operations on tr use the same session.
tr->commit();
```

The setting lasts until the transaction ends. Use `tr->execute()` for all statements in this transaction.
Calling `pool->execute()` would request a second checkout and could [exhaust the pool](#connection-limits).

The [runnable example](../example/pool_checkout/main.cpp) uses a pool with one slot.
It sets the time zone to UTC for one transaction, releases the connection at the
end of the block and checks the original time zone with `pool->execute()`.
Both values can be UTC.

`connection()` checks idle connections for reuse and opens a new connection if none is suitable.
Opening a session or resetting one can block. Use [`connection(deadline)`](#checkout-with-a-deadline) to share a time budget, [`connection_start()`](#nonblocking-checkout) to drive socket waits or [`try_borrow()`](#application-managed-creation) to use only an idle connection.

### Ownership and return

The pool object is neither copyable nor movable. `shared_from_this()` and `weak_from_this()` refer to the pool itself.

<details class="custom-block details">
<summary>Copy, move and destruction of connection_pool</summary>

```c++
~connection_pool() = default;
connection_pool( const connection_pool& ) = delete;
connection_pool( connection_pool&& ) = delete;
void operator=( const connection_pool& ) = delete;
void operator=( connection_pool&& ) = delete;
```

</details>

Copies of the shared pointer share a single checkout. [Serialize access](Connection.md#thread-safety) to that connection.
Saving the result of [`tr->connection()`](Transaction.md#accessing-the-connection) or `pipeline->connection()` retains the checkout even after commit, rollback or pipeline completion.

The connection returns to the pool when the last shared owner releases it.
A `std::weak_ptr` from that checkout expires at this point, even if a later borrower reuses the same connection.

A [cancellation handle](Cancellation.md#query-cancellation) created by a borrower also expires at this point. An unused handle does not keep the connection checked out.
Dispatch holds the checkout alive until the request finishes. If it releases the last owner, pool return and its callbacks can run on the cancelling thread.

Destroying the pool closes its idle connections. Borrowed connections remain usable and close when their last owner releases them.

### Checkout settings

Each checkout copies the pool timeout and polling callback and shares the current logger before removing an idle entry or reserving capacity.
If copying the callback throws, the pool keeps its idle entries and the exception propagates.
Changing pool defaults during checkout leaves this snapshot unchanged.

The pool applies the snapshot once, before [session reset](#resetting-sessions-on-checkout), [initialization](#initializing-new-connections) or direct handoff of an idle connection.
The borrower receives the operation timeout, polling callback and connection logger in effect after initialization.
To configure every checkout, set the pool defaults. With `preserve`, reusing an idle session skips initialization.

### Checkout with a deadline

Pass a `std::chrono::steady_clock::time_point` to `pool->connection(deadline)` to bound checkout and subsequent work on the returned `std::shared_ptr<connection>`.

> [!WARNING]
> The connection keeps the same [deadline](Timeouts.md#one-deadline-for-a-request) after checkout.
> Call `c->reset_deadline()` immediately after checkout if the limit applies only to borrowing.

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
const auto c = pool->connection( deadline );
```

The pool copies the absolute limit. It covers idle selection, [establishment](Connection.md#connection-establishment-with-a-deadline), any `DISCARD ALL`, initialization, validation and handoff.
A valid idle connection under `preserve` still requires no database round trip. A full pool without a reusable connection still throws `pool_exhausted` immediately.

* Timed establishment uses internal socket waits. It ignores libpq's `connect_timeout`, the pool timeout and the pool polling callback.
* Reset and synchronous SQL in `initialize` use the usual polling callback and the earlier of the operation timeout and the checkout deadline.
  During initialization, `deadline()` initially returns the checkout deadline. The initializer can shorten it. Setting a later deadline or calling `reset_deadline()` restores at most the checkout deadline.
  The borrower receives the original checkout deadline even if the initializer shortened it. Changing the relative timeout cannot extend this deadline.
* An already expired deadline throws `tao::pq::timeout_reached` before removing an idle entry or reserving a slot.
  Expiry during creation or reset discards the unfinished session, releases capacity and triggers the usual `create_failed` or `reset_failed` event.
  If a final callback consumes the remaining time after attachment, checkout throws and releases the healthy connection through the normal return path.
* A deadline cannot interrupt blocking work in libpq or application callbacks. The pool checks the time again after initialization and before returning.

Use [nonblocking checkout](#nonblocking-checkout) for caller-managed socket waits.
Code taking the address of the overloaded `connection` member needs a target member function pointer type or a lambda.

## Thread Safety

Each checkout follows the [connection access rules](Connection.md#thread-safety). Borrow separate connections for concurrent commands.

Multiple threads can borrow, return or add connections simultaneously.
You can also call `erase_invalid()` concurrently.
Set pool-wide timeout and polling options before concurrent use, or synchronize changes with `connection()`, `connection_start()`, `execute()`, `try_borrow()`, `add_connection()` and the corresponding getters.
You can read, replace or reset the pool logger concurrently. `log_handler()` returns a shared pointer by value. Configure the logger before installing it and ensure its callbacks are thread-safe.

## Creating Connection Pools

<details class="custom-block details">
<summary><code>connection_pool::create(info, options) → std::shared_ptr&lt;connection_pool&gt;</code></summary>

```c++
template< text_type T >
[[nodiscard]] static auto create( T&& connection_info,
                                  connection_pool_options options
                                  = {} )
   -> std::shared_ptr< connection_pool >;
[[nodiscard]] static auto create(
   const connection_parameters& parameters,
   connection_pool_options options = {} )
   -> std::shared_ptr< connection_pool >;
[[nodiscard]] static auto create(
   std::initializer_list< connection_parameters::entry > entries,
   connection_pool_options options = {} )
   -> std::shared_ptr< connection_pool >;
```

</details>

Omit `options` for the [defaults](#pool-options). The pool owns its configuration. Share the returned pointer to use the same pool.

Call `connection_pool::create(info, options = {})` once per shared configuration. The static factory returns a `std::shared_ptr<connection_pool>`.
The pool is final, noncopyable and nonmovable.

All three overloads accept the same optional second argument, [`connection_pool_options`](#pool-options) by value.
For `info`, use the same [connection information](Connection.md#connection-settings) as `connection::create`.

- A [text argument](Statement.md#text-arguments) containing a connection string or URI
- A reusable `const connection_parameters&`
- Keyword and value pairs in a `std::initializer_list<connection_parameters::entry>`

At creation the pool copies the [connection string➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-CONNSTRING), URI or [structured connection parameters](Connection.md#structured-connection-parameters) and reuses its copy for every new connection.
The [text argument rules](Statement.md#text-arguments) apply even though the pool opens connections lazily.
Invalid text throws `std::invalid_argument` immediately. The validation message omits the connection string.
An empty string uses libpq defaults. The pool copies exactly the supplied view range and leaves even an rvalue string unchanged.
You can change or destroy the original storage as soon as `create()` returns.

For a pointer and a length, pass `std::string_view( data, size )` explicitly so the template can deduce the argument type.

```c++
const auto pool = tao::pq::connection_pool::create( {
   { "dbname", database },
   { "application_name", "report worker" }
}, { .max_connections = 4 } );
```

You can also pass a `tao::pq::connection_parameters` object. Changing or destroying the original leaves the pool's settings unchanged.
The pool retains its copy, including credentials, for its lifetime. Creating a pool opens no connections.
Invalid text and empty keywords fail during parameter construction. An unknown option with a nonempty value raises `tao::pq::connection_error` when checkout or `add_connection()` attempts to connect. The pool releases the reserved capacity and skips initialization.

To configure the default polling function, call [`set_poll_callback()`](#customizable-poll-callback) on the pool.

### Pool options

<details class="custom-block details">
<summary>Members and defaults of <code>connection_pool_options</code></summary>

```c++
struct connection_pool_options
{
   std::function< bool( const pq::connection& ) > validate = {};
   std::function< void( pq::connection& ) > initialize = {};
   std::optional< std::size_t > max_connections = std::nullopt;
   std::optional< std::size_t > max_idle_connections
      = std::nullopt;
   std::function< void() > on_change = {};
   session_reset reset = session_reset::preserve;
};
```

</details>

The pool stores its options for its lifetime. Callback fields use `std::function` and both limits use `std::optional<std::size_t>`.

| Option | Default | Contract |
|---|---|---|
| `validate` | Empty | [`bool(const connection&)`](#custom-validation) |
| `initialize` | Empty | [`void(connection&)`](#initializing-new-connections) |
| `max_connections`, `max_idle_connections` | `std::nullopt` | [Optional size limits](#connection-limits) |
| `on_change` | Empty | [`void()` maintenance notification](#maintenance-notifications) |
| `reset` | `session_reset::preserve` | [Choose whether to reset reused sessions](#resetting-sessions-on-checkout) |

### Connection limits

By default the pool opens connections on demand and keeps all reusable connections idle.
Set either or both limits when creating the pool. They remain fixed for its lifetime.

```c++
const auto pool = tao::pq::connection_pool::create(
   connection_info,
   { .max_connections = 16, .max_idle_connections = 4 }
);
```

This pool can manage up to 16 connections. After a burst of activity, it keeps up to four idle connections for reuse.
Setting a limit does not open any connections.

| Option | Meaning | Default |
| --- | --- | --- |
| `max_connections` | Maximum [total](#pool-statistics), including connections being opened, initialized, checked or returned | Unlimited |
| `max_idle_connections` | Maximum number of idle connections retained for reuse | No additional limit |

A zero idle limit closes every returned connection. This can be useful when only the concurrency limit matters.
A zero total limit or an idle limit greater than an explicit total limit causes `create()` to throw `std::invalid_argument`.

`connection()`, `connection_start()` and `execute()` try to reuse an idle connection first, even at the total limit.
If no suitable idle connection is available and all slots are occupied, `connection()`, `connection_start()` and `execute()` throw [`tao::pq::pool_exhausted`](Error-Handling.md#pool-exhaustion) immediately.
They never wait for a borrower to release a connection. Opening a connection and running its initializer can still take time.
For example, with a limit of one, use the transaction's `execute()` while it holds the only connection. Calling `pool->execute()` would require a second checkout.

The pool checks the idle limit when storing a returned connection and when restoring one after cleanup.
If another return has filled the last idle slot, the pool discards the connection it just checked.
A borrowed connection remains usable even when the idle pool is full.

## Session State

The default `preserve` policy keeps PostgreSQL session state between borrowers. To clear it before reuse, enable [session reset](#resetting-sessions-on-checkout). A connection can be idle and still carry changes from its previous user.
Use [transaction-local timeouts](Timeouts.md#connection-pools) to avoid changing the next borrower's statement and lock limits.
There is no guarantee that consecutive calls to `connection()` or `execute()` use the same session.

| Session state | Effect on later borrowers |
| --- | --- |
| Prepared statements | Names remain available and can conflict with new definitions. |
| Temporary tables | Tables and rows can remain visible, subject to their `ON COMMIT` rules. |
| Session settings | Changes such as `SET search_path` affect how later statements resolve names. |
| Role changes | A session-level `SET ROLE` can change the privileges used by later statements. |
| Session-level advisory locks | Locks remain held until explicitly released or the session ends. |
| `LISTEN` subscriptions | A new handler can receive notifications for a channel a previous borrower subscribed to. |

Prefer [`SET LOCAL`➚](https://www.postgresql.org/docs/current/sql-set.html) inside a transaction for temporary settings and [transaction-level advisory locks➚](https://www.postgresql.org/docs/current/explicit-locking.html#ADVISORY-LOCKS) for work scoped to a transaction.
Call `unlisten()` on the same connection before releasing it if a subscription should end with the checkout.

> [!WARNING]
> Sharing a pool across identities can expose one user's data or privileges to another.
> Use separate pools for different security contexts unless your application reliably isolates session state, including on error paths.

### Discard on return

Call [`discard_on_return()`](Connection.md#discard-on-return) before making session changes that should never reach another borrower.
Marking the connection first also covers exceptions during subsequent operations.
Choose an authorized schema before changing `search_path`. [Quote the schema name](Connection.md#quoting-identifiers) so PostgreSQL reads it as one entry in the path.

```c++
{
   const auto conn = pool->connection();
   conn->discard_on_return();
   const auto schema = conn->quote_identifier( "tenant_a" );
   conn->execute(
      "SELECT set_config('search_path', $1, false)",
      schema );

   // Use this session for tenant-specific work.
}
```

Marking a connection performs no database operation and leaves current transactions and other shared owners free to continue using it.
The mark is permanent for that connection. Repeated calls have the same effect as one call.
The connection still occupies a borrowed slot until its last owner releases it, including any transaction holding the connection.
The pool then closes the connection through its normal discard path, skipping the custom validation callback.
The `release` and `discard` logging events run during return. The maintenance notification follows once the slot is free.
Marking alone triggers no notification.

### Initializing new connections

Use `initialize` to configure each new PostgreSQL session before its first checkout.
For example, prepare the same statements on every connection so that any borrower can execute them.
This example assumes a `users` table with exactly one row for `id = 42` and a non-null `name` for that row.

```c++
using namespace tao::pq::literals;

tao::pq::connection_pool_options options;
options.initialize = []( tao::pq::connection& c ) {
   c.prepare( "find_user",
              "SELECT name FROM users WHERE id = $1" );
};

const auto pool = tao::pq::connection_pool::create(
   connection_info, options );

const auto result = pool->execute( "find_user"_prepared, 42 );
const auto name = result.as< std::string >();
```

Creating the pool opens no connections. When checkout or `add_connection()` opens a new connection, the pool applies its timeout, polling callback and log handler, then calls `initialize`. With the default policy this happens only once per physical connection.
Each new connection must pass the [encoding checks](Connection.md#checking-the-encoding) before initialization.
If a check fails, the operation that opened the connection throws `tao::pq::connection_error`, releases the reserved slot and skips `initialize`.
Set `client_encoding=UTF8` in the connection string if needed. The initializer runs too late to correct an unsupported encoding.

Changes that `initialize` makes to the connection's operation timeout, polling callback or logger last for the [current checkout](#borrowing-connections), including `pool->execute()`.
For example, calling `c.reset_log_handler()` in the initializer disables connection logging for the borrower too.
Keep any references captured by installed callbacks valid through the checkout, which can outlive the pool.
The pool clears notice and notification handlers and their saved exceptions before handing the connection to the borrower.

[`add_connection()`](#application-managed-creation) places the new connection in the idle pool. The first borrower gets fresh checkout defaults and keeps PostgreSQL session state such as prepared statements.

The callback can execute SQL, use transactions and prepare statements. It runs synchronously outside the pool mutex and may run concurrently for different connections.
Capture configuration by value or ensure it remains valid and safe to read throughout the pool's lifetime.

Finish all operations and release transactions and other owners before returning. Follow the [callback ownership rules](#callback-ownership) and do not borrow recursively from the same pool.
Leave [libpq's nonblocking mode](Session.md#underlying-connection-pointer) enabled. The pool checks [validity](#reuse-checks) after initialization.
If the initializer leaves the connection in blocking mode, the pool discards it and raises `tao::pq::error` before calling the custom validator.
The same rejection applies to an unsupported client encoding, an open transaction, an active pipeline, a retained shared owner or a call to `discard_on_return()` during initialization.
Both reset policies reject an initializer that leaves single-row or chunked mode set. [Finish a regular query after streaming](Pipeline.md#opening-a-pipeline-after-streaming) to clear the mode.

If initialization throws, the pool discards the connection and propagates the original exception without retrying.
A failed candidate never enters the idle pool. Discarding a connection cannot undo changes already committed to the database.
A later checkout can try again with a fresh connection.

Returning a connection leaves its [session state](#session-state) intact. With `session_reset::preserve`, initialization does not run again on reuse.
If a borrower deallocates a shared prepared statement or runs `DISCARD ALL`, subsequent borrowers of that session can encounter a missing statement.

### Resetting sessions on checkout

Set `options.reset` when creating the pool to control what happens before a session is lent again. The reset policy is fixed for the pool's lifetime.
The `session_reset` enum in `<tao/pq/session_reset.hpp>` has underlying type `std::uint8_t`.
Stream insertion and `std::format` produce `preserve`, `discard_all` or `<unknown>` for an unrecognized value.

| `connection_pool_options::reset` | On reuse of a previously borrowed session | Additional round trips |
|---|---|---|
| `session_reset::preserve` (default) | Keep PostgreSQL session state and skip initialization | None for built-in checkout |
| `session_reset::discard_all` | Execute `DISCARD ALL`, then run `initialize` again if configured | One for reset, plus any SQL in the initializer |

For example, to give each borrower the same prepared statement and remove statements created by previous borrowers, use the following configuration.

```c++
tao::pq::connection_pool_options options;
options.max_connections = 16;
options.reset = tao::pq::session_reset::discard_all;
options.initialize = []( tao::pq::connection& c ) {
   c.prepare( "find_user",
              "SELECT name FROM users WHERE id = $1" );
};

const auto pool = tao::pq::connection_pool::create(
   connection_info, options );
```

A new session is initialized once before first use. This includes sessions created by `add_connection()`, even if they spend time in the idle pool before checkout.
**Return never runs reset SQL.** Session-level advisory locks, temporary objects and subscriptions can persist while the connection sits idle.
Release resources explicitly or use [`discard_on_return()`](#discard-on-return) if cleanup cannot wait for the next checkout.

With `discard_all`, `connection()`, `connection_start()` and implicit checkouts such as `pool->execute()` follow these steps when reusing a previously borrowed session.

1. Apply the usual [reuse checks](#reuse-checks), including custom validation. Skip rejected candidates. A connection marked for discard never reaches reset.
2. Keep the candidate in [`processing`](#pool-statistics) and apply the checkout's client settings. Run [`DISCARD ALL`➚](https://www.postgresql.org/docs/current/sql-discard.html) outside a transaction on the same backend.
3. Check the command response and built-in connection invariants before running the initializer. The initializer can run repeatedly on the same connection. Use it to restore session defaults and prepared statements. Avoid unrelated side effects.
4. Check ownership and validate again. Deliver the connection with the [settings left by the initializer](#initializing-new-connections). SQL and callbacks run outside the pool mutex.

A reset failure discards the candidate, releases capacity and propagates the exception without trying another session.
This includes SQL errors, transport errors, synchronous [polling timeouts](Timeouts.md#client-side-waits) and initializer exceptions.
An unexpected command response, retained owner or failed post-reset check raises a `tao::pq::error` or subclass.
The [logging callbacks](#pool-lifecycle-events) distinguish failure from abandonment. The pool cannot undo previously committed work.

`DISCARD ALL` restores PostgreSQL settings and session authorization, closes cursors, deallocates prepared statements, clears cached plans and sequence state, drops temporary tables, removes `LISTEN` subscriptions and releases session-level advisory locks.
It preserves the physical connection, authentication and creation timestamp. It cannot guarantee cleanup of arbitrary extension or native libpq state.
Notifications already sent to the old session can be processed during reset, before the next borrower installs handlers. Pool logging can observe them.
Use separate pools for different security contexts. To close every returned session, set `max_idle_connections` to zero.

## Validation and reuse

### Reuse checks

See [Recovery](Error-Handling.md#recovery) for when to discard a checkout and how to assess the outcome of an interrupted command.

The pool checks new connections before lending them. It checks existing connections on return, before reuse and during [cleanup](#cleanup).
After a [transport failure](Error-Handling.md#transport-failures), the native connection is already closed. The checkout still occupies a slot until its last owner releases it, including any transaction or attempt that retains it. The pool then discards it.

It discards a connection if any of the following conditions hold.

**Transaction and protocol state**

- libpq reports a transaction status other than idle. This includes an active command, an open or failed transaction, and an unknown status.
- taoPQ still holds a [provisional result](Transaction.md#nonblocking-result-retrieval), even if libpq reports an idle connection.
- Pipeline mode is still enabled.
- The connection retains single-row or chunked mode outside a pipeline and no reset is pending.

**Connection settings and disposal**

- The connection was marked with [`discard_on_return()`](#discard-on-return).
- libpq is in blocking mode. The pool checks `PQisnonblocking()` and discards the connection without attempting to restore the mode.
- libpq reports a `client_encoding` other than `UTF8` or cannot report it. The pool discards the connection without attempting to restore the encoding.

Even a fully drained stream can leave libpq in a mode that [prevents pipeline entry](Pipeline.md#opening-a-pipeline-after-streaming).
With `preserve`, finish a regular query on the same connection before returning it to make it eligible for reuse.
With [`discard_all`](#resetting-sessions-on-checkout), the pool can keep an otherwise valid connection after the borrower drains the stream.
Sending the scheduled `DISCARD ALL` clears the mode before initialization and handoff. No extra query is needed.

For example, `pool->execute( "BEGIN" )` leaves a transaction open when the temporary connection is released, so the pool discards it.
Use a [transaction](Transaction.md) to keep related statements on one connection.

The built-in checks inspect local state without querying the server. Only connections that pass them reach the [validation callback](#custom-validation).
Keep the client encoding unchanged during checkout. The pool cannot detect changes while the connection is borrowed.
An idle connection can still fail on its next operation.
If the pool cannot allocate storage for a returned connection, it discards it.

### Custom validation

Use `validate` to apply additional checks. With no validation callback, only the [built-in checks](#reuse-checks) apply.

For example, to retire connections after 55 minutes, compare the current time with [`created_at()`](Connection.md#connection-age).

```c++
using namespace std::chrono_literals;

tao::pq::connection_pool_options options;
options.validate = []( const tao::pq::connection& c ) {
   const auto now = std::chrono::steady_clock::now();
   return now - c.created_at() < 55min;
};

const auto pool = tao::pq::connection_pool::create(
   connection_info, options );
```

The pool checks the connection when it opens, before lending an idle connection, on return and during `erase_invalid()`.
Built-in checks always run first. The callback runs only if they pass. Return `true` to accept the connection or `false` to discard it.

- On checkout, the pool skips rejected idle connections. If none qualify, it tries to open one new connection.
- If a new or reinitialized connection fails validation, `connection()`, checkout `poll()` or `add_connection()` throws `tao::pq::error` without retrying. The connection never reaches a borrower.
- On return or cleanup, a rejected connection is simply closed.
- If the callback throws, the pool reports the exception through [`validation_failed`](#pool-lifecycle-events) and treats the connection as rejected. The callback exception never escapes, including during destruction.

The example limits reuse. A borrower can hold a connection past the cutoff. Idle connections can remain open until the next checkout or cleanup.
Call `erase_invalid()` periodically if idle connections should close sooner. Allow enough time for outstanding operations when choosing a cutoff for a firewall deadline.

Keep the callback fast, nonblocking and thread-safe. It can run concurrently on different connections and always runs outside the pool mutex.
Inspect only local state. Follow the [callback ownership rules](#callback-ownership). Do not execute SQL or recursively borrow from or clean up the same pool.
Make sure any captured references remain valid for the lifetime of the pool.
For new connections, validation follows initialization. For idle connections, validation precedes application of checkout defaults. On return it runs after the pool clears the borrower's timeout, deadline and callbacks.

## Event loops and application-managed connections

### Nonblocking checkout

```c++
[[nodiscard]] auto connection_start() -> connection_pool_attempt;
```

```c++
// connection_pool_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() -> std::shared_ptr< connection >;
```

<details class="custom-block details">
<summary>Copy, move and destruction of connection_pool_attempt</summary>

```c++
connection_pool_attempt( const connection_pool_attempt& )
   = delete;
connection_pool_attempt( connection_pool_attempt&& ) noexcept;
auto operator=( const connection_pool_attempt& )
   -> connection_pool_attempt& = delete;
auto operator=( connection_pool_attempt&& ) noexcept
   -> connection_pool_attempt&;
~connection_pool_attempt();
```

</details>

Use `pool->connection_start()` when the application drives socket waits. Call `poll()` **immediately**.
The returned `connection_pool_attempt` produces a `std::shared_ptr<connection>` from `poll()`. While the pointer is empty, use `interest() const` to get the next `socket_interest`.
The [event-loop example](../example/event_loop/main.cpp) uses the [common polling protocol](Event-Loop.md#polling-an-attempt) for both a new session and an idle checkout.
If checkout needs I/O, follow the [readiness and rearming rules](Event-Loop.md#readiness-and-event-triggering) for each fresh interest.

The [example helpers](../example/attempt.hpp) check the caller's deadline before submission, before polling and around each wait.
Check once more before passing the connection to the caller. Initialization or validation can consume the remaining time.

```c++
auto checkout( tao::pq::connection_pool& pool,
               const pg_usec_time_t deadline )
   -> std::shared_ptr< tao::pq::connection >
{
   check_deadline( deadline );
   auto c = complete( pool.connection_start(), deadline );

   check_deadline( deadline );
   return c;
}
```

The last check releases a late checkout through normal pool return on expiry.
This application deadline does not set a deadline on the returned connection.

- **Idle connection.** `connection_start()` validates idle entries, most recently returned first, skipping rejected entries.
  When no reset is required, it checks out the first suitable connection immediately. The connection already counts as `borrowed` and the first `poll()` transfers it to the caller.
  There is no socket wait. Calling `interest()` on a ready checkout throws `std::logic_error`.
- **Session reset.** With [`discard_all`](#resetting-sessions-on-checkout), `connection_start()` submits reset SQL for a previously borrowed session.
  Call `poll()` immediately. After each empty result watch for reading, plus writing while output remains buffered. Either event can resume polling.
  The reset uses neither the polling callback nor the pool timeout. Supply your own deadline. The slot stays in `processing` through reinitialization and validation.
- **New connection.** `connection_start()` reserves one slot in `creating` and starts connecting.
  The first `poll()` returns an empty pointer requesting a writable socket.
  After each empty result, read the current socket and direction again. Wait for just that direction, then call `poll()` again.
  The slot remains reserved through initialization and validation. Success moves it to `borrowed`.
- **No capacity.** `connection_start()` throws `tao::pq::pool_exhausted` immediately.
  The pool keeps no wait queue. To retry later, use [maintenance notifications](#maintenance-notifications) to wake your scheduler and recheck availability.

`connection_start()` captures the [checkout defaults](#checkout-settings) when it starts the attempt.
Establishment uses neither the polling callback nor the pool timeout. Set your own deadline and abandon the attempt on expiry.
The [libpq limitations](Connection.md#nonblocking-connection-establishment) apply, including DNS lookups and ignored `connect_timeout`.
Initialization, validation, logging and maintenance callbacks still run synchronously on the calling thread.
One `connection_start()` call can inspect and discard every idle entry before starting a new connection. To [limit work per event-loop turn](Event-Loop.md#buffered-data-and-fairness), set `max_idle_connections` and keep validation inexpensive.
In particular, SQL in an initializer can block the event loop both on creation and after reset. For slow initialization, consider [creating idle connections on a worker](#application-managed-creation).

Connection errors can surface from `connection_start()` or `poll()`. Initialization and validation follow the [same error rules](#initializing-new-connections) as synchronous checkout.
A failed creation releases its reservation without retrying. An empty result from `poll()` keeps the attempt pending.
Returning a connection or propagating an error from checkout consumes the attempt and releases its reference to the pool.
Calls on a consumed or moved-from attempt throw `std::logic_error`. Serialize access to each attempt.
Calling `poll()` or `interest()` recursively during `poll()` throws `std::logic_error` and leaves the outer call in control.

You can [move the handle between calls](Event-Loop.md#attempt-lifetime). Callbacks, including initialization, validation and logging, must not move, overwrite or destroy the active handle.
The attempt keeps the pool alive until completion or abandonment.
The returned [checkout](#ownership-and-return) holds only a weak reference to the pool.
Destroying or overwriting a pending attempt closes the connection and frees its slot, including during reset. No reset or rollback SQL is run by the destructor.
Destroying or overwriting a ready attempt returns its checkout through the usual reuse checks.

### Application-managed creation

```c++
[[nodiscard]] auto try_borrow()
   -> std::shared_ptr< pq::connection >;
```

Use `pool->try_borrow()` to avoid opening a connection on the request path.
It returns a `std::shared_ptr<connection>`. To replenish the pool separately, call [`add_connection()`](#adding-an-idle-connection).

`try_borrow()` requires `session_reset::preserve`. With `discard_all` it throws `std::logic_error` before inspecting the idle pool, even when the pool is empty or a fresh connection is available.
Use [`connection_start()`](#nonblocking-checkout) for caller-managed socket waits with reset enabled.

`try_borrow()` skips and discards invalid idle connections, applies the current checkout defaults to a valid connection and returns it.
If no valid idle connection is available, it returns an empty pointer even when the pool has room to grow.
It never waits for capacity, initiates a connection, runs the initializer or sends a query.
It still takes the pool mutex briefly and can run validation and logging callbacks.

```c++
if( const auto conn = pool->try_borrow() ) {
   // Use conn for this request.
}
else {
   // Defer the request or report an unavailable connection.
}
```

### Adding an idle connection

```c++
[[nodiscard]] auto add_connection() -> bool;
```

Call `add_connection()` from startup code or an application-owned maintenance thread to open, initialize and validate one new connection synchronously.
Existing idle connections remain available to borrowers.
The method returns `true` once the new connection has entered the idle list. Another thread can immediately borrow it.
The pool starts no threads and performs no retries.

Bound the number of additions per pass. Other threads can borrow new connections as fast as the worker creates them.
Here `target_idle` is the desired idle count. The caller handles exceptions and schedules the next pass.

```c++
void replenish( tao::pq::connection_pool& pool,
                const std::size_t target_idle )
{
   pool.erase_invalid();

   constexpr std::size_t max_additions = 4;

   for( std::size_t i = 0;
        i < max_additions && pool.size() < target_idle;
        ++i ) {
      if( !pool.add_connection() ) {
         break;
      }
   }
}
```

An addition reserves both a total slot and an idle slot before opening the connection.
If either is unavailable, the call returns `false` without attempting creation. This includes a pool with `max_idle_connections` set to zero.
Pending additions count once in `creating` and do not appear in `idle` until ready.
A concurrent return or cleanup cannot use a reserved idle slot and can therefore discard a connection while an addition is pending.

Creation and initialization exceptions propagate to the caller. A failed validation raises `tao::pq::error`.
Failure releases both reservations. The pool clears the operation timeout and [client callbacks](#callback-ownership) before storing the new connection, as it does on return.
[Prepared statements](#initializing-new-connections) and other session state survive.

Keep ordinary requests on `try_borrow()` if the application must control all connection creation.
Calling `connection()`, `connection_start()` or `pool->execute()` can still open a connection independently of the maintenance thread.

## Monitoring and maintenance

### Pool statistics

```c++
[[nodiscard]] auto empty() const noexcept -> bool;
[[nodiscard]] auto size() const noexcept -> std::size_t;
[[nodiscard]] auto borrowed() const noexcept -> std::size_t;
[[nodiscard]] auto statistics() const noexcept
   -> connection_pool_statistics;
```

<details class="custom-block details">
<summary>Counters and <code>total()</code> in <code>connection_pool_statistics</code></summary>

```c++
struct connection_pool_statistics
{
   std::size_t idle = 0;
   std::size_t borrowed = 0;
   std::size_t creating = 0;
   std::size_t processing = 0;

   [[nodiscard]] auto total() const noexcept -> std::size_t;
};
```

</details>

`size()` counts idle connections. `empty()` returns `true` when that count is zero.
`borrowed()` counts each connection on loan once, even when several owners share it.
The count includes connections held by ready checkout attempts. It excludes connections being created, validated, reset or returned.
Both counts use `std::size_t`. All three methods and `statistics()` are `const noexcept`.
These observations can change between calls in a multithreaded application. Use [`statistics()`](#pool-statistics) when you need several counts from the same instant.

`statistics()` returns a `tao::pq::connection_pool_statistics` value. This independent snapshot captures all counts at the same instant.
You can call `statistics()` from an initialization, validation or logging callback.

```c++
const auto stats = pool->statistics();
std::clog << stats.idle << " idle, "
          << stats.borrowed << " borrowed, "
          << stats.creating << " opening, "
          << stats.processing << " processing, "
          << stats.total() << " total\n";
```

Each connection or pending creation occupies exactly one slot in the snapshot.

| Field | What it counts |
| --- | --- |
| `idle` | Connections available for checkout, equivalent to `size()` at that instant. |
| `borrowed` | Connections on loan, equivalent to `borrowed()` at that instant. |
| `creating` | Reservations for new connections, including establishment, initialization and initial validation. |
| `processing` | Existing connections removed from the idle list for checkout or cleanup, or being returned by their last owner. This includes reset, reinitialization and discarding these connections. |

`total()` adds the four counts. It measures the pool's current commitments. A pending creation counts even before PostgreSQL has accepted a connection.
A checkout reserves a new slot in `creating` only when no connection is idle and the total limit allows it.
The pool releases that slot on failure or transfers it to `borrowed` on success.
Returning a connection moves its slot from `borrowed` to `processing` until the pool stores or discards it.
A connection marked for discard still counts toward the total until disposal finishes.

Concurrent checkouts and `add_connection()` calls cannot exceed `max_connections`.
Reading the counts reserves no capacity. Another caller can take the last slot before your next checkout.

### Idle connection ages

```c++
[[nodiscard]] auto snapshot() const -> connection_pool_snapshot;
```

```c++
struct connection_pool_snapshot
{
   connection_pool_statistics statistics;
   std::vector< std::chrono::steady_clock::time_point >
      idle_created_at;
};
```

Use `snapshot() const` when a maintenance decision depends on both pool counts and the ages of idle connections.
The snapshot includes the [creation timestamp](Connection.md#connection-age) of each connection that was idle when the pool recorded the counts.
The resulting `tao::pq::connection_pool_snapshot` owns its data and remains valid after the pool changes or is destroyed.

For example, with a lifetime of 60 minutes and a replacement lead time of five minutes, count connections that will reach the limit within five minutes or have already reached it.

```c++
using namespace std::chrono_literals;

const auto state = pool->snapshot();
const auto cutoff = std::chrono::steady_clock::now() - 55min;
const auto expiring = std::ranges::count_if(
   state.idle_created_at,
   [ cutoff ]( const auto t ) { return t <= cutoff; } );
```

`state.statistics.idle == state.idle_created_at.size()` always holds.
Timestamps have no guaranteed order. They measure age since connection establishment began, regardless of how long a session has been idle.
Borrowed connections and those undergoing creation or processing contribute to the counts only.
Taking a snapshot performs no validation, checkout or database operation and triggers no notification.

`statistics()` takes constant time and does not allocate. `snapshot()` takes time and storage proportional to the number of idle connections.
An allocation failure propagates to the caller and leaves the pool unchanged.
Allow room under both limits for old and replacement connections to coexist.

### Cleanup

```c++
void erase_invalid();
```

Call `erase_invalid()` to apply the [reuse checks](#reuse-checks) to idle connections. It returns `void`. Borrowed connections are unaffected. The pool runs no background cleanup thread. Cleanup checks one idle connection at a time. While it is being checked, that connection is temporarily unavailable and excluded from `size()`. Concurrent checkouts and returns can change which connections a cleanup pass examines.

### Maintenance notifications

Set `connection_pool_options::on_change` to wake an application-owned maintenance thread when the pool changes.

> [!WARNING]
> Run a maintenance pass before waiting. A new pool is empty. If every request uses `try_borrow()`, an empty pool can stay empty indefinitely because a failed borrow alone produces no notification.

One worker can use a shared flag to remember a change that arrives before it starts waiting. Include `<atomic>`, `<memory>` and `<stop_token>`.

```c++
const auto pending =
   std::make_shared< std::atomic< bool > >( false );
const auto wake = [ pending ] {
   pending->store( true );
   pending->notify_one();
};

const auto pool = tao::pq::connection_pool::create(
   connection_info,
   { .max_connections = 16, .on_change = wake } );
```

In the worker, use the [bounded maintenance pass](#adding-an-idle-connection) above.
The worker receives a `std::stop_token stop` and keeps copies of `pool`, `pending` and `wake`.
Handle creation failures at the worker boundary. If you retry, apply a delay or a retry deadline even when a failure wakes the worker.

```c++
std::stop_callback wake_on_stop( stop, wake );

while( true ) {
   pending->store( false );
   if( stop.stop_requested() ) {
      break;
   }

   replenish( *pool, 4 );
   pending->wait( false );
}
```

Clear the flag **before** checking for shutdown and inspecting the pool. A change during the pass, including a successful addition, then causes another pass without sleeping.
To shut down, request stop and join the worker. The stop callback wakes a waiting worker. If a maintenance pass is already in progress, shutdown waits for it to finish.

The `on_change` callback runs after the pool updates its counts and releases its locks.
It runs synchronously on the thread performing the operation, which can be the thread releasing the last shared pointer to a connection.
Calls can overlap. Keep the callback thread-safe, short and nonblocking.
It may inspect `statistics()` or `snapshot()`. Do not modify the same pool recursively from the callback.
Avoid capturing a shared pointer to the pool in its own callback.

- Checkout, return, discard and successful addition trigger a notification.
- Nonblocking creation or reset triggers a notification when the attempt starts with a reserved slot and another on checkout, failure or abandonment.
- Failed creation also triggers a notification after releasing the reservations.
- An empty checkout attempt, a capacity refusal or a cleanup pass that retains every connection produces no notification by itself.
- Changes within one operation can be combined. Other threads may already have changed the pool again when the callback runs.

Treat each wakeup as a reason to check current state. Do not rely on notification counts or ordering.
Time passing alone does not trigger a callback. For age-based replacement, arrange a timed wakeup as well, for example with a condition variable and a predicate protected by its mutex.

Maintenance notifications operate independently of logging. If the callback throws, the pool reports the exception through [`on_change_failed`](#pool-lifecycle-events) and preserves the original operation's result or exception.

## Checkout defaults and callbacks

### Operation timeout

```c++
[[nodiscard]] auto timeout() const noexcept
   -> std::optional< std::chrono::milliseconds >;
void set_timeout(
   const std::chrono::milliseconds timeout ) noexcept;
void reset_timeout() noexcept;
```

Use `pool->set_timeout(duration)` with `std::chrono::milliseconds` to limit [synchronous waits](Connection.md#timeouts) on future checkouts.
Call `reset_timeout()` to remove the limit. Both return `void`.
`timeout() const` returns a copy as `std::optional<std::chrono::milliseconds>`, initially `std::nullopt`.
All three operations are `noexcept`.

The operation timeout does not limit connection establishment. For a budget that includes setup, use [checkout with a deadline](#checkout-with-a-deadline).

### Customizable `poll()`-callback

Use `set_poll_callback()` to choose the [polling function](Callbacks.md#customizable-poll-callback) for future checkouts.

`poll_callback()` returns a const reference to the pool’s default polling callback. [Copy the function](Callbacks.md#callback-getter-ownership) to keep the current callback after replacement, reset or destruction of the pool.

```c++
[[nodiscard]] auto poll_callback() const noexcept
   -> const std::function< poll::callback >&;
```

The pool stores the supplied function by value. These operations are non-throwing, though constructing or copying the argument can throw before the setter runs.

```c++
void set_poll_callback(
   std::function< poll::callback > poll_cb ) noexcept;
void reset_poll_callback() noexcept;
```

Calling `reset_poll_callback()` or passing `{}`, `nullptr` or an empty `std::function` to `set_poll_callback()` restores the built-in poller for future checkouts.
Each checkout copies the pool callback once at startup, including when reusing an idle connection.
Synchronous reset, initialization and the borrower use the same callable, including its mutable state, until the connection callback is replaced or reset.
Changing the pool default leaves existing checkouts and pending nonblocking checkout attempts unchanged.

Resetting the callback [on a borrowed connection](Callbacks.md#customizable-poll-callback) selects the built-in poller for that checkout, even if the pool has a custom default.
Returning the connection releases its callback. The next checkout applies the pool's current default.

### Callback Ownership

The pool follows the same [callback getter ownership rules](Callbacks.md#callback-getter-ownership) as a connection.
A reference from `poll_callback()` observes changes to the pool default. A snapshot from `log_handler()` keeps the selected logger alive.
Follow the [thread safety rules](#thread-safety) when changing pool defaults.

The pool restores the default [error verbosity and context visibility](Session.md#error-verbosity-and-context) after initialization and when a borrower returns a connection.
Native [protocol tracing](Session.md#native-protocol-tracing) is outside this cleanup. Disable it before releasing a borrowed connection.

The pool clears the [connection deadline](Connection.md#timeouts) on return under both session reset policies.
Each borrower starts with the deadline supplied at checkout, or none by default. Deadlines set by the initializer do not carry over.
To include checkout in [one request deadline](Timeouts.md#one-deadline-for-a-request), pass it to [`connection(deadline)`](#checkout-with-a-deadline) or drive a [nonblocking checkout](#nonblocking-checkout).

You can override the [checkout settings](#checkout-settings) on a borrowed connection. A transaction that holds the connection keeps its callbacks active. On return, the connection clears its operation timeout and releases its log handler, polling callback and all notice and notification handlers. It also clears their saved exceptions. Install application handlers each time you borrow a connection.
Use the active connection logger's `log->connection.notice` callback for [server notices and warnings](Notifications.md#server-notices-and-warnings), including during `pool->execute()`. Retrieve any saved notice exception before returning a borrowed connection.
Keep the checkout alive [throughout notification delivery](Callbacks.md#lifetime-during-calls). Exceptions from explicit delivery propagate to the caller.
The next borrower inherits neither the handlers nor any saved exception, even when reusing the same PostgreSQL session.
The session's [`LISTEN` subscriptions](#session-state) can still be active.

A [notification handler snapshot](Notifications.md#handling-messages) retained by the borrower keeps the callable and its captures alive without registering it on the next checkout.

`add_connection()` and `erase_invalid()` keep the pool alive through cleanup, maintenance notifications and failure logging, even if a callback releases the last external owner.
This guarantee also applies when the operation throws. Keep any objects captured by reference alive until the callbacks finish.

In `initialize`, `validate` and pool lifecycle logging callbacks, use the supplied connection only during the callback. Do not retain a reference, raw pointer, shared pointer or weak pointer to it. This restriction includes cancellation handles created inside these callbacks. A weak pointer obtained during initialization or validation can still refer to the connection during another user's checkout.

For a callback installed by a borrower, use a `std::weak_ptr` obtained from that checkout if the callback needs to refer back to the connection. It expires when the last owner releases the checkout. Capturing a shared pointer to the connection creates an ownership cycle that prevents its return to the pool.

A [saved notification exception](Notifications.md#ownership-of-saved-notification-exceptions) that owns the connection can also keep it checked out indefinitely.
The pool can clear pending exceptions only once the connection is returned. Take the exception before releasing the checkout and avoid retaining the connection in the exception itself.

### Pool-Wide Logging

```c++
[[nodiscard]] auto log_handler() const noexcept
   -> std::shared_ptr< const pq::log >;
void set_log_handler(
   std::shared_ptr< const pq::log > log ) noexcept;
void reset_log_handler() noexcept;
```

Logging is disabled by default. Call `pool->set_log_handler(log)` with a configured `std::shared_ptr<const tao::pq::log>` to enable it. The pool retains the handler until you replace it, call `pool->reset_log_handler()`, or destroy the pool. `log_handler() const` returns a copy of the shared pointer. The setter and reset function return `void`. All three operations are `noexcept`.

The same [logging exception policy](Logging.md#logging) applies to pool-wide and connection-specific handlers.
Changes apply to subsequent borrows. Connections already in use keep their current handler.

To customize logging for one borrow, change the [connection logger](Logging.md#logging) only between calls on that connection.
Use `connection->set_log_handler()` to install a separate handler or `connection->reset_log_handler()` to disable logging. The initializer can also [override the connection logger](#initializing-new-connections) for the current checkout. Never modify it through a retained mutable alias.

The pool owns its logger, so capturing `pool` by value in one of its callbacks creates an [ownership cycle](Logging.md#avoiding-ownership-cycles). Pool lifecycle callbacks already receive the pool by reference. For a connection callback that also needs the pool, capture a `std::weak_ptr` by value. A borrowed connection can outlive the pool, so check the result of `lock()` before using it.

```cpp
auto log = std::make_shared< tao::pq::log >();
const std::weak_ptr weak_pool{ pool };
log->connection.timeout = [ weak_pool ]( const auto& ) {
   if( const auto owner = weak_pool.lock() ) {
      std::clog << "Connections on loan at timeout: "
                << owner->borrowed() << '\n';
   }
};

pool->set_log_handler( std::move( log ) );
```

### Pool Lifecycle Events

<details class="custom-block details">
<summary>Exact callback signatures for <code>log::connection_pool</code></summary>

```c++
struct connection_pool_t
{
   using create_t
      = std::function< void( const pq::connection_pool& ) >;
   using connection_event_t
      = std::function< void( const pq::connection_pool&,
                             const pq::connection& ) >;

   operation< create_t, connection_event_t > create;

   create_t create_failed;
   connection_event_t borrow;
   connection_event_t release;
   connection_event_t discard;
   connection_event_t validation_failed;
   create_t on_change_failed;
   create_t create_abandoned;

   operation< connection_event_t, connection_event_t > reset;
   create_t reset_failed;
   create_t reset_abandoned;

} connection_pool;
```

</details>

Install callbacks on `log->connection_pool` to trace the pool itself. A connection-specific logger override only affects operations on that connection.

#### Opening a session

| Callback | When it runs |
| --- | --- |
| `create.before` | After reserving a slot in `creating`, before attempting to open a connection. |
| `create.result` | After initialization and validation succeed. For synchronous and nonblocking checkout the slot has moved to `borrowed`. For `add_connection()` it is still in `creating` until the callback finishes. |
| `create_failed` | After releasing the failed creation reservation. Use `std::current_exception()` to inspect the exception before taoPQ rethrows it. |
| `create_abandoned` | After closing a pending connection and releasing its reservation on destruction or move assignment. Abandonment does not emit `create_failed`. |

#### Resetting a session

| Callback | When it runs |
| --- | --- |
| `reset.before` | After selecting a reusable session, before applying client settings and submitting `DISCARD ALL`. The slot is in `processing`. |
| `reset.result` | After reset, initialization and validation succeed and the slot moves to `borrowed`, before `borrow`. |
| `reset_failed` | After discard and capacity release. Inspect `std::current_exception()` before the exception propagates. |
| `reset_abandoned` | After discard and capacity release when a pending reset is abandoned. No `reset_failed` is emitted. |

#### Borrowing, returning and discarding

| Callback | When it runs |
| --- | --- |
| `borrow` | When the connection is ready, with the settings the borrower receives. |
| `release` | After the last borrower releases the connection and the slot moves to `processing`, before clearing callbacks and checking whether it can be reused. |
| `on_change_failed` | When the maintenance callback throws. Inspect the exception using `std::current_exception()`. |
| `validation_failed` | When the validation callback throws. Inspect the exception using `std::current_exception()`. Returning `false` skips this event. |
| `discard` | When a marked connection is returned, on reset failure or abandonment, when initialization fails or a connection fails validation during creation, on return, on checkout, or during `erase_invalid()`, or when the pool cannot store a connection because of the idle limit or an allocation failure. |

Every callback receives a `const tao::pq::connection_pool&`. All except `create.before`, `create_failed`, `create_abandoned`, `reset_failed`, `reset_abandoned` and `on_change_failed` also receive a `const tao::pq::connection&`. Use these references only during the callback. Callbacks run outside the pool's locks, so they can inspect [pool statistics](#pool-statistics).

A successful checkout from the same pool inside `borrow` invokes `borrow` again if the logger is unchanged.
To [avoid unbounded recursion](Logging.md#logging), defer additional checkouts until the callback returns or limit them explicitly.

An exhausted checkout or an addition refused for lack of capacity emits no `create` or `create_failed` events.
A successful `add_connection()` emits `create.before` and `create.result` without `borrow` or `release`.
A successful `try_borrow()` emits `borrow` and the usual `release` when the last owner lets go.
A checkout uses the same pool logger for creation, reset and borrowing even if the initializer changes the connection logger. The connection logger also observes the reset SQL.

Release and discard each use the pool's current logger. A failed initialization or rejected new connection emits `discard` followed by `create_failed`, without `borrow` or `release`. An invalid return emits both `release` and `discard`.

Destroying the pool does not emit discard events for idle connections. Connections that outlive the pool no longer report lifecycle events.

## Related pages

- <a name="migrating-derived-pools"></a>[Migrating derived pools](Migration.md#migrating-derived-pools)

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
