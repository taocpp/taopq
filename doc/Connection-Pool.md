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
> The default policy preserves session state. A later borrower can inherit a changed role or search path.
> Use separate pools for different security contexts. [Choose how to isolate session state](#session-state) before sharing a pool.

[Choose a checkout method](#choosing-a-checkout-method) · [Other pool operations](#other-pool-operations) · [Set limits](#connection-limits)

## Choosing a checkout method

For one independent statement, use [`pool->execute()`](#executing-statements).
When several operations must share a session, borrow once and keep the connection.
For [transaction retries](#retrying-a-transaction), decide whether you need that same session across attempts.
All four methods try to reuse a suitable idle connection first.

| Method | Best for | Can open a session | Socket waits | No capacity |
|---|---|---|---|---|
| [`connection()`](#borrowing-connections) | Synchronous work | Yes | Synchronous | Throws `pool_exhausted` |
| [`connection(deadline)`](#checkout-with-a-deadline) | One deadline for checkout and subsequent synchronous work | Yes | Synchronous, bounded | Throws `pool_exhausted` |
| [`connection_start()`](#nonblocking-checkout) | Event loops | Yes | Caller-managed | Throws `pool_exhausted` |
| [`try_borrow_idle()`](#application-managed-creation) | Idle sessions only | No | None | Returns an empty pointer |

> [!IMPORTANT]
> **Checkout never waits for pool capacity.** A deadline limits work such as opening or resetting a session.
> If every slot is occupied and no idle connection qualifies, both `connection()` overloads and `connection_start()` throw [`pool_exhausted`](Error-Handling.md#pool-exhaustion) immediately.
> To retry later, arrange for [maintenance notifications](#maintenance-notifications) to wake your scheduler **before** attempting checkout. Remember any wakeup that arrives between a failed checkout and going to sleep.

With [`session_reset::discard_all`](#resetting-sessions-on-checkout), both `connection()` overloads perform any required reset synchronously.
With `connection_start()`, your event loop drives the reset. Application callbacks, including initialization, still run synchronously.

`try_borrow_idle()` requires the default `session_reset::preserve` policy. It returns an empty pointer when no suitable connection is idle, even if the pool can grow.
With `discard_all`, it throws `std::logic_error` even when the pool is empty.

## Other pool operations

| Method | Purpose |
|---|---|
| [`create()`](#creating-connection-pools) | Configure a pool without opening connections |
| [`execute()`](#executing-statements) | Run one independent statement |
| [`retry_transaction()`](#retrying-a-transaction) | Retry a replayable transaction with a fresh checkout per attempt |
| [`add_connection()`, `add_connection(deadline)`](#adding-an-idle-connection) | Open one idle connection, returning `false` if there is no room |
| [`erase_invalid()`](#cleanup) | Remove unsuitable idle connections |
| [`statistics()`](#pool-statistics) | Count idle and borrowed connections, pending creations and connections being processed |
| [`snapshot()`](#idle-connection-ages) | Inspect pool counters and idle connection ages |

- **Session policy** · [Options](#pool-options) · [Initialization](#initializing-new-connections) · [Reset](#resetting-sessions-on-checkout) · [Validation](#custom-validation)
- **Monitoring** · [Pool lifecycle events](#pool-lifecycle-events) · [Maintenance notifications](#maintenance-notifications)
- **[Checkout defaults](#checkout-settings)** · [`timeout()`](#operation-timeout) · [`poll_callback()`](#customizable-poll-callback) · [`log_handler()`](#pool-wide-logging)

## Executing Statements

For one independent statement, [`pool->execute(statement, args...)`](Statement.md#execute) [borrows a connection](#borrowing-connections), waits for a [`result`](Result.md) and releases its owner after execution.

See [statement submission](Transaction.md#statement-submission) and [statement outcomes](Transaction.md#statement-outcomes) for exceptions after checkout. A failed checkout sends no application statement.

`connection_pool::execute()` validates SQL and copies SQL [string views](Statement.md#string-views) before checkout.
It borrows parameter arguments during checkout and converts them only after the transaction checks succeed.
Keep [borrowed SQL text](Statement.md#statement-types), [prepared statement identifiers](Statement.md#prepared-statements), [dynamic parameter lists](Statement.md#combining-input-lists) and borrowed argument buffers alive and unchanged throughout the call, including during initialization and validation.

A prepared name resolves on whichever session the pool lends for that call. Use [initialization](#initializing-new-connections) to provide the same definition on every session, or borrow a single connection for both preparation and execution.
A missing name raises `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`). This `execute()` call never retries on a different session.

## Retrying a transaction

Use `pool->retry_transaction(f, options = {})` for [replayable work](Transaction.md#replay-safety) that can run on any suitable session.
The same [synchronous work and result requirements](Transaction.md#callable-and-result-lifetime) apply to pool and connection retries.
If the work depends on a particular session, [borrow once](#borrowing-connections) and call `conn->retry_transaction()` on that connection.

| Behavior | Retry through the pool | Retry on a borrowed connection |
|---|---|---|
| Checkout | Once per attempt | Once before calling the helper |
| PostgreSQL session | Can change between attempts | Same throughout the call |
| Reset and initialization | Normal rules on each checkout | Initial checkout only |
| Pool capacity during backoff | Checkout released for others | Slot stays occupied |
| [Replacement after closure](#when-can-a-retry-use-another-connection) | Possible after an eligible commit rejection | Never |

Both calls below use the same [`leave_shift` callable](Transaction.md#replay-safety) and serializable isolation. Choose one.

**Allow a different session on each attempt.** This is sufficient for `leave_shift` when every session can access the same `on_call` table.

```c++
const bool removed = pool->retry_transaction(
   leave_shift,
   { .transaction = { .isolation = tao::pq::isolation_level::serializable } } );
```

**Keep one session.** Use this form when you need to set up session state on `conn` before the first attempt.

```c++
const auto conn = pool->connection();

const bool removed = conn->retry_transaction(
   leave_shift,
   { .transaction = { .isolation = tao::pq::isolation_level::serializable } } );
```

### Checkout and backoff

For each attempt, `pool->retry_transaction()` follows these steps.

1. Borrow a connection under the usual [checkout](#choosing-a-checkout-method) and [validation](#custom-validation) rules.
2. Start a new top-level transaction, run the work and try to commit if it returns normally.
3. After an [eligible failure](Transaction.md#failure-and-replay-rules), finish cleanup and release the checkout before backoff.
4. If another attempt is allowed and time remains, call [`on_retry`](Transaction.md#retry-callback) if configured.
5. Check the deadline again before borrowing for the next attempt.

The next checkout can return the same session, another idle session or a newly opened one. The pool reserves neither a session nor a slot during backoff.
With a one-connection pool, another borrower can take the only slot during `on_retry`. The next checkout can then throw [`pool_exhausted`](Error-Handling.md#pool-exhaustion) before the work runs again. Checkout never waits for capacity.

With `conn->retry_transaction()`, the caller holds the checkout throughout backoff. In a one-connection pool, a second checkout from `on_retry` would itself throw `pool_exhausted`.
With either overload, release [copies of the transaction and connection pointers](Transaction.md#callable-and-result-lifetime) acquired inside the work before it ends.

### Session state across attempts

Keeping one session preserves access to objects established before the retry loop. Rollback still undoes transactional changes made during a failed attempt.

| What the work requires | How to provide it |
|---|---|
| Isolation or access mode | Specify it in the [retry options](Transaction.md#options-and-ownership) instead of relying on session defaults. |
| Transaction-local settings | Run `SET LOCAL` inside the callable on every attempt. |
| Common prepared statements | [Prepare them during initialization](#initializing-new-connections) and keep their definitions intact. |
| An existing temporary table | Retry on the connection that owns it. |
| Temporary data created during an attempt | Recreate any data lost to rollback on the next attempt. |
| Session-specific settings | Borrow once or establish the required settings consistently on every session. |
| Transaction-level advisory locks | Acquire them again on each attempt. |
| Session-level advisory locks | Keep the owning connection and release the locks explicitly before returning it. |

[Session reset](#resetting-sessions-on-checkout) controls what borrowers inherit. Only holding the checkout guarantees continuity.
The pool runs [`initialize`](#initializing-new-connections), if configured, on new sessions and after successful resets, outside the managed transaction. Any work it commits survives a failed attempt.

* With `preserve`, a reused session skips initialization and can carry changes from another borrower.
* With `discard_all`, the pool clears a previously borrowed session and runs initialization again on checkout, even if the same session returns for the next attempt. The first checkout of a session added by `add_connection()` skips both steps.

### One deadline for checkout and retries

For a replayable callable `work`, pass a single [retry deadline](Transaction.md#retry-deadline) to the pool. Every checkout uses the same absolute time point. Opening, resetting and initializing a session all consume that budget.

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
pool->retry_transaction( work, { .deadline = deadline } );
```

When borrowing once, pass the same time point to both calls. The [checkout deadline](#checkout-with-a-deadline) covers acquisition and subsequent connection operations. The retry helper also checks its deadline around backoff.

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
const auto conn = pool->connection( deadline );

conn->retry_transaction( work, { .deadline = deadline } );
```

Time spent in `on_retry` counts in both cases. Checks are cooperative and cannot interrupt application callbacks or blocking libpq calls. The [relative operation timeout](Timeouts.md#connection-pools) still applies independently.

### When can a retry use another connection?

A new checkout is possible only under the [automatic replay rules](Transaction.md#failure-and-replay-rules), within the attempt and deadline limits.

| Failure | Can the pool try another checkout? |
|---|---|
| Eligible error during work followed by successful rollback | Yes. The original session may also be reused. |
| Eligible rejection of `COMMIT` followed by connection closure during cleanup | Yes. PostgreSQL confirmed rejection, so the pool can replace the closed connection. |
| Rollback failure or connection loss during ordinary work | No. |
| [Uncertain commit](Error-Handling.md#transaction-outcomes) | No. Reconcile the outcome before replay. |
| Checkout, initialization or transaction start failure | No, even for a serialization failure or deadlock. |

A failed checkout propagates immediately, even after `on_retry` has run. The connection overload never reconnects.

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

Use `pool->connection()` when several operations must share a session. It returns a `std::shared_ptr<connection>` for exclusive use by the borrower.
A transaction retains its connection, so a [paused stream](Event-Loop.md#consumer-backpressure) still occupies a pool slot.
You can borrow and start a transaction in one expression.

```c++
const auto tr = pool->connection()->transaction();
tr->execute( "SET LOCAL search_path TO pg_catalog" );
// Further operations on tr use the same session.
tr->commit();
```

The setting lasts until the transaction ends. Use `tr->execute()` for all statements in this transaction.
Calling `pool->execute()` would request a second checkout and could [exhaust the pool](#connection-limits).

The [runnable example](../example/pool_checkout/main.cpp) fills a one-slot pool at startup with a [five-second deadline](#adding-an-idle-connection).
It sets the time zone to UTC for one transaction, releases the connection at the
end of the block and checks the original time zone with `pool->execute()`.
Both values can be UTC.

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
A finished transaction or pipeline releases its reference to the checkout. [Saving the connection pointer](Transaction.md#pool-checkouts) from `tr->connection()` or `pipeline->connection()` keeps the checkout alive.

An [active COPY transfer](Bulk-Transfer.md#ownership-and-lifetimes) retains the checkout through its transaction. Borrowed row and field views do not extend the checkout.
During [COPY recovery](Bulk-Transfer.md#connection-reuse-and-retry-decisions), keep your own checkout reference until cleanup, any cancellation dispatch and required rollback have finished.
The connection returns to the pool when the last shared owner releases it.
A `std::weak_ptr` from that checkout expires at this point, even if a later borrower reuses the same connection.

A [cancellation handle](Cancellation.md#query-cancellation) created by a borrower also expires at this point. An unused handle does not keep the connection checked out.
Dispatch holds the checkout alive until the request finishes. If it releases the last owner, pool return and its callbacks can run on the cancelling thread.

Destroying the pool closes its idle connections. Borrowed connections remain usable and close when their last owner releases them.

### Checkout settings

Before removing an idle entry or reserving capacity, each checkout copies the pool timeout and polling callback once and shares the current logger.
If copying the polling callback throws, the pool keeps its idle entries and the exception propagates.
Changing the pool defaults leaves this snapshot unchanged, including during a nonblocking checkout.

The pool applies the snapshot once, before [session reset](#resetting-sessions-on-checkout), [initialization](#initializing-new-connections) or direct handoff of an idle connection.
The initializer can override the timeout, polling callback and logger for this checkout. With `preserve`, reusing an idle session skips initialization.

| Setting | What the borrower receives | On return |
|---|---|---|
| [Operation timeout](#operation-timeout) | Pool timeout unless overridden | Cleared |
| [Polling callback](#customizable-poll-callback) | Copy of the pool callback unless overridden | Built-in poller restored |
| [Connection logger](#pool-wide-logging) | Shared pool logger unless overridden | Released |
| [Deadline](#checkout-with-a-deadline) | Original checkout deadline, if supplied | Cleared |
| [Notice](Notifications.md#server-notices-and-warnings) and [notification handlers](Notifications.md#handling-messages) | None | Removed |
| [Saved handler exceptions](Notifications.md#ownership-of-saved-notification-exceptions) | None | Cleared |
| [Error verbosity and context visibility](Session.md#error-verbosity-and-context) | Defaults | Defaults restored |
| [Native protocol tracing](Session.md#native-protocol-tracing) | Unchanged by the pool | Disable before return |

These rules apply under both reset policies. You can override settings on a borrowed connection.
Install application handlers on each checkout and retrieve saved exceptions before returning it.
PostgreSQL [session state](#session-state) follows separate rules. For example, a `LISTEN` subscription can outlive its handler.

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
[Checkout never waits for pool capacity](#choosing-a-checkout-method), even with a deadline.

* Timed establishment uses internal socket waits. It ignores libpq's `connect_timeout`, the pool timeout and the pool polling callback.
* Reset and synchronous SQL in `initialize` use the usual polling callback and the earlier of the operation timeout and the checkout deadline.
  During initialization, `deadline()` initially returns the checkout deadline. The initializer can shorten it. Setting a later deadline or calling `reset_deadline()` restores at most the checkout deadline.
  The borrower receives the original checkout deadline even if the initializer shortened it. Changing the relative timeout cannot extend this deadline.
* An already expired deadline throws `tao::pq::timeout_reached` before removing an idle entry or reserving a slot.
  Expiry during creation or reset discards the unfinished session, releases capacity and triggers the usual `create_failed` or `reset_failed` event.
  If a final callback consumes the remaining time after attachment, checkout throws and releases the healthy connection through the normal return path.
* A deadline cannot interrupt blocking work in libpq or application callbacks. The pool checks the time again after initialization and before returning.

## Thread Safety

Each checkout follows the [connection access rules](Connection.md#thread-safety). Borrow separate connections for concurrent commands.
If the commands can run in order, a [pipeline](Pipeline.md#choosing-pipeline-mode) can reduce waits on a single checkout.

Multiple threads can borrow, return or add connections simultaneously.
You can also call `erase_invalid()` concurrently.
You can read, replace or reset the [operation timeout](#operation-timeout) and pool logger concurrently. `log_handler()` returns a shared pointer by value. Configure the logger before installing it and ensure its callbacks are thread-safe.

Set the pool polling callback before concurrent use, or synchronize changes with `poll_callback()`, checkouts (including `execute()` and `retry_transaction()`) and `add_connection()`.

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
   connection_parameters parameters,
   connection_pool_options options = {} )
   -> std::shared_ptr< connection_pool >;
```

</details>

Call `connection_pool::create(info, options = {})` once per shared configuration. Share the returned `std::shared_ptr<connection_pool>` to use the same pool.
The pool is final, noncopyable and nonmovable.

Both overloads take the optional [`connection_pool_options`](#pool-options) by value.
For `info`, pass a [connection string or URI](Connection.md#connection-strings), a [`connection_parameters` object](Connection.md#structured-connection-parameters) or a list of keyword and value pairs.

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

The pool takes `connection_parameters` by value. Pass `params` to keep using your settings or `std::move( params )` to transfer them to the pool.
The pool retains the settings, including credentials, for its lifetime. Creating a pool opens no connections.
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

A pool at its total limit can still lend a suitable idle connection.
If none qualifies, `execute()` and [checkout methods that can open a connection](#choosing-a-checkout-method) throw [`tao::pq::pool_exhausted`](Error-Handling.md#pool-exhaustion) immediately.

The pool checks the idle limit when storing a returned connection and when restoring one after cleanup.
If another return has filled the last idle slot, the pool discards the connection it just checked.
A borrowed connection remains usable even when the idle pool is full.

## Session State

A connection can pass every [reuse check](#reuse-checks) and still carry changes from its previous borrower.
For example, a successful `SET search_path` in autocommit leaves the connection idle with the new search path.
Use [validation](#custom-validation) to decide whether to retain a connection. To control what later borrowers inherit, choose a strategy for each kind of session change.

| Application requirement | Recommended approach |
|---|---|
| Run independent statements without persistent session changes | Use the default [`session_reset::preserve`](#resetting-sessions-on-checkout) policy. |
| Keep several operations on one session | [Borrow once](#borrowing-connections) and keep the connection. |
| Change settings such as [timeouts](Timeouts.md#connection-pools) temporarily | Use [`SET LOCAL`➚](https://www.postgresql.org/docs/current/sql-set.html) inside a transaction. |
| Hold an advisory lock for one transaction | Use a [transaction-level advisory lock➚](https://www.postgresql.org/docs/current/explicit-locking.html#ADVISORY-LOCKS). |
| Install common settings or prepared statements | Configure [`initialize`](#initializing-new-connections). |
| Clear session state before reuse | Set [`session_reset::discard_all`](#resetting-sessions-on-checkout). |
| Restore application defaults after clearing session state | [Combine `discard_all` with `initialize`](#resetting-sessions-on-checkout). |
| Prevent reuse of a particular connection | Call [`discard_on_return()`](#discard-on-return) before making changes. |
| Serve different security contexts | [Create separate pools](#creating-connection-pools). |

### What later borrowers can inherit

Consecutive calls to `connection()` or `execute()` can use different sessions.
When the pool reuses a session under `preserve`, the following changes can survive.

| Session state | Effect on later borrowers |
| --- | --- |
| Prepared statements | Names remain available and can conflict with new definitions. |
| Temporary tables | Tables and rows can remain visible, subject to their `ON COMMIT` rules. |
| Session settings | Changes such as `SET search_path` affect how later statements resolve names. |
| Role changes | A session-level `SET ROLE` can change the privileges used by later statements. |
| Session-level advisory locks | Locks remain held until explicitly released or the session ends. |
| `LISTEN` subscriptions | A new handler can receive notifications for a channel a previous borrower subscribed to. |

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

Creating the pool opens no connections. When checkout or `add_connection()` opens a new connection, the pool applies the [checkout settings](#checkout-settings) before calling `initialize`. With the default policy this happens only once per physical connection.
Each new connection must pass the [encoding checks](Connection.md#checking-the-encoding) before initialization.
If a check fails, the operation that opened the connection throws `tao::pq::connection_error`, releases the reserved slot and skips `initialize`.
Set `client_encoding=UTF8` in the connection string if needed. The initializer runs too late to correct an unsupported encoding.

For example, calling `c.reset_log_handler()` during checkout initialization disables connection logging for the borrower, including during `pool->execute()`.
Keep any references captured by installed callbacks valid through the checkout, which can outlive the pool.

[`add_connection()`](#application-managed-creation) places the new connection in the idle pool. The first borrower gets fresh checkout defaults and keeps PostgreSQL session state such as prepared statements.

The callback can execute SQL, use transactions and prepare statements. It runs synchronously outside the pool mutex and may run concurrently for different connections.
Capture configuration by value or ensure it remains valid and safe to read throughout the pool's lifetime.

Finish all operations and release transactions and other owners before returning. Follow the [callback ownership rules](#callback-lifetimes-and-ownership) and do not borrow recursively from the same pool.
Leave [libpq's nonblocking mode](Session.md#underlying-connection-pointer) enabled. The pool checks [validity](#reuse-checks) after initialization.
If the initializer leaves the connection in blocking mode, the pool discards it and raises `tao::pq::error` before calling the custom validator.
The same rejection applies to an unsupported client encoding, an open transaction, an active pipeline, a retained shared owner or a call to `discard_on_return()` during initialization.
Both reset policies reject an initializer that leaves chunk mode set. [Finish a regular query after streaming](Pipeline.md#opening-a-pipeline-after-streaming) to clear the mode.

If initialization throws, the pool discards the connection and propagates the original exception without retrying.
A failed candidate never enters the idle pool. Discarding a connection cannot undo changes already committed to the database.
A later checkout can try again with a fresh connection.

Returning a connection leaves its [session state](#session-state) intact. With `session_reset::preserve`, initialization does not run again on reuse.
If a borrower deallocates a shared prepared statement or runs `DISCARD ALL`, subsequent borrowers of that session can encounter a missing statement.

### Resetting sessions on checkout

Set `options.reset` when creating the pool to control what happens before a session is lent again. The reset policy is fixed for the pool's lifetime.
The `session_reset` enum in `<tao/pq/session_reset.hpp>` has underlying type `std::uint8_t`.
Stream insertion and `std::format` produce `preserve`, `discard_all` or `<unknown>` for an unrecognized value.

| Event | `session_reset::preserve` (default) | `session_reset::discard_all` |
|---|---|---|
| New session | Run `initialize` if configured | Run `initialize` if configured |
| Return to the idle list | Keep session state | Keep session state until reuse |
| Next checkout of a previously borrowed session | Keep session state and skip initialization | Run `DISCARD ALL`, then `initialize` if configured |
| Extra round trips on reuse | None for built-in checkout | One for reset, plus any SQL in the initializer |
| [`try_borrow_idle()`](#application-managed-creation) | Supported | Throws `std::logic_error` |

**Reset runs on checkout.** Session-level advisory locks, temporary objects and subscriptions can persist while the connection sits idle.
Release resources explicitly or use [`discard_on_return()`](#discard-on-return) if cleanup cannot wait for the next checkout.

The [initializer](#initializing-new-connections) runs once for each new session and again after each successful reset.
A session created by `add_connection()` is already initialized when it enters the idle list. Its first checkout skips reset and initialization.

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

After a failure, decide [whether to discard the checkout](Error-Handling.md#returning-a-pooled-connection) separately from [whether to retry the command](Error-Handling.md#retry-decisions).
If [cleanup closes the connection after a confirmed commit](Transaction.md#cleanup-after-confirmation), keep the successful result and release the checkout.

The pool checks new connections before lending them. It checks existing connections on return, before reuse and during [cleanup](#cleanup).
After a [transport failure](Error-Handling.md#transport-failures), the native connection is already closed. The checkout still occupies a slot until its last owner releases it, including any transaction or attempt that retains it. The pool then discards it.

It discards a connection if any of the following conditions hold.

**Transaction and protocol state**

- libpq reports a transaction status other than idle. This includes an active command, an open or failed transaction, and an unknown status.
- taoPQ still holds a [provisional result](Transaction.md#nonblocking-result-retrieval), even if libpq reports an idle connection.
- [Pipeline mode is still enabled](Pipeline.md#abandonment-and-reuse).
- The connection retains chunk mode outside a pipeline and no reset is pending.

**Connection settings and disposal**

- The connection was marked with [`discard_on_return()`](#discard-on-return).
- libpq is in blocking mode. The pool checks `PQisnonblocking()` and discards the connection without attempting to restore the mode.
- libpq reports a `client_encoding` other than `UTF8` or cannot report it. The pool discards the connection without attempting to restore the encoding.

Even a [fully drained stream](Transaction.md#reusing-a-connection-after-streaming) can leave libpq in a mode that [prevents pipeline entry](Pipeline.md#opening-a-pipeline-after-streaming).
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
   return ( now - c.created_at() ) < 55min;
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
Inspect only local state. Follow the [callback ownership rules](#callback-lifetimes-and-ownership). Do not execute SQL or recursively borrow from or clean up the same pool.
Make sure any captured references remain valid for the lifetime of the pool.
For new connections, validation follows initialization. For idle connections, validation precedes application of checkout defaults. On return it runs after the pool clears the borrower's timeout, deadline and callbacks.

## Event loops and application-managed connections

### Nonblocking checkout

For [application-managed transaction retries](Transaction.md#application-managed-retries), use `connection_start()` when a new checkout is needed. Retain the checkout across attempts only when the work depends on that session.

```c++
[[nodiscard]] auto connection_start() -> connection_pool_attempt;
```

```c++
// connection_pool_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() & -> std::shared_ptr< connection >;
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
See [how to schedule more requests than connections](#scheduling-more-requests-than-connections) for a complete example.
The returned `connection_pool_attempt` produces a `std::shared_ptr<connection>` from `poll()`. While the pointer is empty, use `interest() const` to get the next `socket_interest`.
Use the [same polling protocol](Event-Loop.md#polling-an-attempt) for new sessions and idle connections.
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
  No attempt is returned. See [how to arrange a retry](#choosing-a-checkout-method).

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

#### Scheduling more requests than connections

The [nonblocking pool example](../example/nonblocking_pool/main.cpp) runs six independent queries on one thread.
The application keeps pending requests in an array. It starts two checkouts with `connection_start()`, one per slot, before waiting for either socket.

When checkout completes, `request::poll()` submits the query with [`execute_start()`](Event-Loop.md#running-one-statement) and polls it immediately.
The query attempt keeps the checkout alive until completion. The result remains valid after the connection returns to the pool.
Once `request::poll()` has verified the result, it returns `true`. The loop calls `start_next()` to refill that slot or retire it if no requests remain.

One ten-second deadline covers the entire batch, including time spent waiting for a slot.
On expiry or any failure, the example reports the error and abandons outstanding work.

The loop is the pool's only borrower, so matching the number of slots to `max_connections` bounds concurrency.
If other callers share the pool, handle [`pool_exhausted`](#choosing-a-checkout-method) even when your loop has a free slot.

### Application-managed creation

```c++
[[nodiscard]] auto try_borrow_idle()
   -> std::shared_ptr< pq::connection >;
```

Use `pool->try_borrow_idle()` to avoid opening a connection on the request path.
It returns a `std::shared_ptr<connection>`. To replenish the pool separately, call [`add_connection()`](#adding-an-idle-connection).

`try_borrow_idle()` requires `session_reset::preserve`. With `discard_all` it throws `std::logic_error` before inspecting the idle pool, even when the pool is empty or a fresh connection is available.
See [checkout methods that support reset](#choosing-a-checkout-method).

`try_borrow_idle()` skips and discards invalid idle connections, applies the current checkout defaults to a valid connection and returns it.
If no valid idle connection is available, it returns an empty pointer even when the pool has room to grow.
It never opens a connection, runs the initializer or sends a query.
It still takes the pool mutex briefly and can run validation and logging callbacks.

```c++
if( const auto conn = pool->try_borrow_idle() ) {
   // Use conn for this request.
}
else {
   // Defer the request or report an unavailable connection.
}
```

### Adding an idle connection

```c++
[[nodiscard]] auto add_connection() -> bool;
[[nodiscard]] auto add_connection(
   std::chrono::steady_clock::time_point deadline ) -> bool;
```

Call `add_connection()` from startup code or an application-owned maintenance thread to open, initialize and validate one new connection synchronously.
Existing idle connections remain available to borrowers.
The method returns `true` once the new connection has entered the idle list. Another thread can immediately borrow it.
The pool starts no threads and performs no retries.

An addition reserves both a total slot and an idle slot before opening the connection.
If either is unavailable, the call returns `false` without attempting creation. This includes a pool with `max_idle_connections` set to zero.
Pending additions count once in `creating` and do not appear in `idle` until ready.
A concurrent return or cleanup cannot use a reserved idle slot and can therefore discard a connection while an addition is pending.

Pass a `steady_clock` deadline to limit establishment, initialization and validation together.
As with [timed checkout](#checkout-with-a-deadline), establishment ignores libpq's `connect_timeout` and uses internal socket waits.
Synchronous SQL in `initialize` uses the earlier of the operation timeout and the deadline. The initializer can shorten the deadline but cannot extend it.
Without a deadline, establishment uses libpq's usual synchronous behavior.

- An expired deadline throws `tao::pq::timeout_reached` before the capacity check, even when the pool is full. Neither overload waits for capacity.
- If the deadline expires during creation, the pool throws `tao::pq::timeout_reached`, discards the unfinished session, releases both reservations and triggers [`create_failed`](#pool-lifecycle-events).
- The final deadline check follows successful validation. A slow `create.result` callback can delay publication without turning success into a timeout. Blocking libpq calls and application callbacks can delay return past the deadline.

**Bound each maintenance pass.** Other threads can borrow new connections as fast as the worker creates them.
This example shares five seconds across at most four additions after cleanup. The caller handles exceptions and schedules the next pass.

```c++
void replenish( tao::pq::connection_pool& pool,
                const std::size_t target_idle )
{
   pool.erase_invalid();

   using namespace std::chrono_literals;
   const auto deadline = std::chrono::steady_clock::now() + 5s;
   constexpr std::size_t max_additions = 4;

   for( std::size_t i = 0;
        ( i < max_additions ) && ( pool.statistics().idle < target_idle );
        ++i ) {
      if( !pool.add_connection( deadline ) ) {
         break;
      }
   }
}
```

Other creation and initialization exceptions propagate to the caller. A failed validation raises `tao::pq::error`. Each failure releases both reservations.
On success, the pool clears the deadline, operation timeout and [client callbacks](#checkout-settings) before storing the new connection. The next borrower gets fresh checkout settings.
[Prepared statements](#initializing-new-connections) and other session state survive.

Keep ordinary requests on `try_borrow_idle()` if the application must control all connection creation.
Calling `connection()`, `connection_start()` or `pool->execute()` can still open a connection independently of the maintenance thread.

## Monitoring and maintenance

### Pool statistics

Use `statistics()` for monitoring and diagnostics, including inside initialization, validation and logging callbacks.
Read related counters from one call so they describe the same instant.

```c++
const auto stats = pool->statistics();
std::clog << stats.idle << " idle, "
          << stats.borrowed << " borrowed, "
          << stats.creating << " opening, "
          << stats.processing << " processing, "
          << stats.total() << " total\n";
```

`stats.idle == 0` means no connection is waiting in the idle list.
The pool might still have room to grow, be opening its first connection or have every connection on loan.
`stats.total() == 0` means all slots are free.
When [estimating memory for concurrent streams](Performance.md#concurrent-streams), include results retained after checkout ends.

> [!IMPORTANT]
> **Reading statistics reserves no capacity.** Another caller can take the last slot before your next checkout.
> [Attempt checkout directly](#choosing-a-checkout-method) and handle `pool_exhausted` or an empty result from `try_borrow_idle()`.

```c++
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

Each connection or pending creation occupies exactly one slot in the snapshot.

| Field | What it counts |
| --- | --- |
| `idle` | Connections in the idle list, awaiting checkout. |
| `borrowed` | Connections on loan, including those held by ready checkout attempts. Each connection counts once, even with several owners. |
| `creating` | Reservations for new connections, including establishment, initialization and initial validation. |
| `processing` | Existing connections removed from the idle list for checkout or cleanup, or being returned by their last owner. This includes reset, reinitialization and discarding these connections. |

`total()` adds the four counts. It measures the pool's current commitments. A pending creation counts even before PostgreSQL has accepted a connection.
A checkout reserves a new slot in `creating` only when no connection is idle and the total limit allows it.
The pool releases that slot on failure or transfers it to `borrowed` on success.
Returning a connection moves its slot from `borrowed` to `processing` until the pool stores or discards it.
A connection marked for discard still counts toward the total until disposal finishes.

Concurrent checkouts and `add_connection()` calls cannot exceed `max_connections`.

#### Reading the counters

For a pool with `max_connections = 4`, compare these snapshots.

| Situation | `idle` | `borrowed` | `creating` | `processing` | `total()` |
|---|---:|---:|---:|---:|---:|
| Newly created pool | 0 | 0 | 0 | 0 | 0 |
| First connection opening | 0 | 0 | 1 | 0 | 1 |
| Two connections in use | 0 | 2 | 0 | 0 | 2 |
| Two in use and two idle | 2 | 2 | 0 | 0 | 4 |
| All four in use | 0 | 4 | 0 | 0 | 4 |
| Three in use and one being reset | 0 | 3 | 0 | 1 | 4 |
| All four returned and retained | 4 | 0 | 0 | 0 | 4 |

With four slots occupied, the pool can still lend a suitable idle connection. With four connections on loan, a new checkout finds no capacity.

#### Diagnosing pool usage

Look for patterns across samples. Use [pool lifecycle events](#pool-lifecycle-events) to investigate individual operations.

| Observation | What to investigate |
|---|---|
| `borrowed` stays high | Long operations, unfinished transactions or [retained owners](#ownership-and-return) |
| `creating` stays high | Connection establishment, initialization or initial validation |
| `processing` stays high | Reset, validation, cleanup or return callbacks |
| `idle` stays high | Whether the [idle limit](#connection-limits) fits the workload |
| Frequent [`pool_exhausted`](Error-Handling.md#pool-exhaustion) | Request concurrency, checkout duration and pool limits |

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

Call `erase_invalid()` to apply the [reuse checks](#reuse-checks) to idle connections. It returns `void`. Borrowed connections are unaffected. The pool runs no background cleanup thread. Cleanup checks one idle connection at a time. During the check, that connection is temporarily unavailable and moves from `idle` to `processing` in the [pool statistics](#pool-statistics). Concurrent checkouts and returns can change which connections a cleanup pass examines.

### Maintenance notifications

Set `connection_pool_options::on_change` to wake an application-owned maintenance thread when the pool changes.

> [!WARNING]
> Run a maintenance pass before waiting. A new pool is empty. If every request uses `try_borrow_idle()`, an empty pool can stay empty indefinitely because a failed borrow alone produces no notification.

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
- A checkout that finds no capacity, an empty `try_borrow_idle()` or a refused `add_connection()` produces no notification by itself.
- A cleanup pass that retains every connection normally stays silent. If a concurrent checkout reports `pool_exhausted` or `try_borrow_idle()` returns empty while cleanup is checking the last idle connection, restoring availability triggers a notification.
- Changes within one operation can be combined. Other threads may already have changed the pool again when the callback runs.

Treat each wakeup as a reason to check current state. Several unsuccessful requests can share a wakeup, and another borrower may already have taken the connection. Do not rely on notification counts or ordering.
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
The default is no limit (`std::nullopt`). Call `reset_timeout()` to restore it.
Each checkout and `add_connection()` captures the timeout at the start of the operation. Changing it leaves pending attempts and borrowed connections unchanged.

The operation timeout does not limit connection establishment. For a budget that includes setup, use [`connection(deadline)`](#checkout-with-a-deadline) or [`add_connection(deadline)`](#adding-an-idle-connection).

### Customizable `poll()`-callback

Use `set_poll_callback()` to choose the [polling function](Callbacks.md#customizable-poll-callback) for future checkouts.

`poll_callback()` returns a const reference to the pool’s default polling callback. [Copy the function](Callbacks.md#callback-getter-ownership) to keep the current callback after replacement, reset or destruction of the pool.

```c++
[[nodiscard]] auto poll_callback() const noexcept
   -> const std::function< poll::callback >&;
```

The pool stores the supplied function by value. Constructing or copying the argument can throw before the setter runs.

```c++
void set_poll_callback(
   std::function< poll::callback > poll_cb ) noexcept;
void reset_poll_callback() noexcept;
```

Calling `reset_poll_callback()` or passing `{}`, `nullptr` or an empty `std::function` to `set_poll_callback()` restores the built-in poller for future checkouts.
Synchronous reset, initialization and the borrower use the same callable, including its mutable state, until the connection callback is replaced or reset.

Resetting the callback [on a borrowed connection](Callbacks.md#customizable-poll-callback) selects the built-in poller for that checkout, even if the pool has a custom default.

### Callback lifetimes and ownership

Use [synchronous callbacks](Callbacks.md#callbacks-and-coroutines) for `initialize` and `on_change`. Both discard any returned task.
The pool follows the same [callback getter ownership rules](Callbacks.md#callback-getter-ownership) as a connection.
A reference from `poll_callback()` observes changes to the pool default. A snapshot from `log_handler()` keeps the selected logger alive.
Follow the [thread safety rules](#thread-safety) when changing pool defaults.

A transaction that holds the connection keeps its callbacks active. Keep the checkout alive [throughout notification delivery](Callbacks.md#lifetime-during-calls).
Exceptions from explicit delivery propagate to the caller.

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

Logging is disabled by default. Call `pool->set_log_handler(log)` to enable it.
The pool retains the handler until you replace it, call `pool->reset_log_handler()` or destroy the pool.
See [checkout settings](#checkout-settings) for when borrowers receive the new logger.

The same [logging exception policy](Logging.md#logging) applies to pool-wide and connection-specific handlers.
Use the active connection logger's `log->connection.notice` callback for [server notices and warnings](Notifications.md#server-notices-and-warnings), including during `pool->execute()`.

To customize logging for one borrow, change the [connection logger](Logging.md#logging) only between calls on that connection.
Use `connection->set_log_handler()` to install a separate handler or `connection->reset_log_handler()` to disable logging. Never modify it through a retained mutable alias.

The pool owns its logger, so capturing `pool` by value in one of its callbacks creates an [ownership cycle](Logging.md#avoiding-ownership-cycles). Pool lifecycle callbacks already receive the pool by reference. For a connection callback that also needs the pool, capture a `std::weak_ptr` by value. A borrowed connection can outlive the pool, so check the result of `lock()` before using it.

```cpp
auto log = std::make_shared< tao::pq::log >();
const std::weak_ptr weak_pool{ pool };
log->connection.timeout = [ weak_pool ]( const auto& ) {
   if( const auto owner = weak_pool.lock() ) {
      std::clog << "Connections on loan at timeout: "
                << owner->statistics().borrowed << '\n';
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
A successful `try_borrow_idle()` emits `borrow` and the usual `release` when the last owner lets go.
A checkout uses the same pool logger for creation, reset and borrowing even if the initializer changes the connection logger. The connection logger also observes the reset SQL.

Release and discard each use the pool's current logger. A failed initialization or rejected new connection emits `discard` followed by `create_failed`, without `borrow` or `release`. An invalid return emits both `release` and `discard`.

Destroying the pool does not emit discard events for idle connections. Connections that outlive the pool no longer report lifecycle events.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
