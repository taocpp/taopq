# Connection Pool

Opening a new connection to the database server involves several time-consuming steps: establishing a physical channel (a socket or named pipe), performing the initial server handshake, negotiating encryption if SSL is enabled, parsing the connection string, authenticating with the server, and more.

In practice, most applications use only one or a few different configurations for connections.
This means that during application execution, many identical connections will be repeatedly opened and closed.
To minimize the cost of opening connections, taoPQ provides connection pools.

A pool keeps idle connections open for reuse. Each checkout gives the borrower exclusive use of one connection.
**By default, checking out a valid idle connection requires no database round trip.** The pool preserves [PostgreSQL session state](#session-state), so separate borrowers can affect each other.
Choose [`session_reset::discard_all`](#resetting-sessions-on-checkout) to reset and reinitialize a session before lending it again.

## Synopsis

```c++
namespace tao::pq
{
   namespace poll
   {
      enum class status
      {
         timeout,
         readable,
         writable,
         again
      };

      using callback = status( const int socket,
                               const bool wait_for_write,
                               const int timeout_ms );
   }

   class connection;
   struct log;

   struct socket_interest;

   class connection_pool_attempt final
   {
   public:
      connection_pool_attempt( connection_pool_attempt&& ) noexcept;
      auto operator=( connection_pool_attempt&& ) noexcept -> connection_pool_attempt&;

      auto interest() const -> socket_interest;
      auto poll() -> std::shared_ptr< connection >;
   };

   enum class session_reset : std::uint8_t
   {
      preserve,
      discard_all
   };

   struct connection_pool_options
   {
      std::function< bool( const connection& ) > validate = {};
      std::function< void( connection& ) > initialize = {};
      std::optional< std::size_t > max_connections = std::nullopt;
      std::optional< std::size_t > max_idle_connections = std::nullopt;
      std::function< void() > on_change = {};
      session_reset reset = session_reset::preserve;
   };

   struct connection_pool_statistics
   {
      std::size_t idle = 0;
      std::size_t borrowed = 0;
      std::size_t creating = 0;
      std::size_t processing = 0;

      auto total() const noexcept -> std::size_t;
   };

   struct connection_pool_snapshot
   {
      connection_pool_statistics statistics;
      std::vector< std::chrono::steady_clock::time_point > idle_created_at;
   };

   class connection_pool final
      : public std::enable_shared_from_this< connection_pool >
   {
   public:
      template< text_type T >
      static auto create( T&& connection_info, connection_pool_options options = {} )
         -> std::shared_ptr< connection_pool >;
      static auto create( const connection_parameters& parameters, connection_pool_options options = {} )
         -> std::shared_ptr< connection_pool >;
      static auto create( std::initializer_list< connection_parameters::entry > entries, connection_pool_options options = {} )
         -> std::shared_ptr< connection_pool >;

      // non-copyable, non-movable
      connection_pool( const connection_pool& ) = delete;
      connection_pool( connection_pool&& ) = delete;
      void operator=( const connection_pool& ) = delete;
      void operator=( connection_pool&& ) = delete;

      // timeout handling
      auto timeout() const noexcept
         -> std::optional< std::chrono::milliseconds >;

      void set_timeout( const std::chrono::milliseconds timeout ) noexcept;
      void reset_timeout() noexcept;

      // customizable poll()-callback
      auto poll_callback() const noexcept
         -> const std::function< tao::pq::poll::callback >&;

      void set_poll_callback( std::function< tao::pq::poll::callback > poll_cb ) noexcept;
      void reset_poll_callback() noexcept;

      // default log handler
      auto log_handler() const noexcept
         -> std::shared_ptr< const pq::log >;
      void set_log_handler( std::shared_ptr< const pq::log > log ) noexcept;
      void reset_log_handler() noexcept;

      // borrow a connection
      auto connection()
         -> std::shared_ptr< pq::connection >;

      auto connection( std::chrono::steady_clock::time_point deadline )
         -> std::shared_ptr< pq::connection >;

      auto connection_start() -> connection_pool_attempt;

      // borrow only an existing idle connection
      auto try_borrow() -> std::shared_ptr< pq::connection >;

      // open one new idle connection
      auto add_connection() -> bool;

      template< typename F >
      auto retry_transaction( F&& f, transaction_retry_options options = {} );

      // direct statement execution
      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      auto execute( S&& statement, As&&... as ) -> result;

      // checks whether the pool contains idle connections
      auto empty() const noexcept
        -> bool;

      // number of idle connections
      auto size() const noexcept
        -> std::size_t;

      // number of borrowed connections
      auto borrowed() const noexcept
        -> std::size_t;

      // snapshot of all pool counts
      auto statistics() const noexcept -> connection_pool_statistics;
      auto snapshot() const -> connection_pool_snapshot;

      // cleanup
      void erase_invalid();
   };
}
```

See [statement types](Statement.md#statement-types) for the accepted SQL and prepared statement arguments.

## Creating Connection Pools

A connection pool is created by calling `tao::pq::connection_pool`'s static `create()`-method.

```c++
template< tao::pq::text_type T >
auto tao::pq::connection_pool::create( T&& connection_info,
                                       tao::pq::connection_pool_options options = {} )
    -> std::shared_ptr< tao::pq::connection_pool >;
```

At creation the pool copies the [connection string➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-CONNSTRING), URI or [structured connection parameters](Connection.md#structured-connection-parameters) and reuses its copy for every new connection.
The [text argument rules](Statement.md#text-arguments) apply even though the pool opens connections lazily.
Invalid text throws `std::invalid_argument` immediately. The validation message omits the connection string.
An empty string uses libpq defaults. The pool copies exactly the supplied view range and leaves even an rvalue string unchanged.
You can change or destroy the original storage as soon as `create()` returns.

If you take the address of the text factory, use `const std::string_view&` in place of the previous by-value `std::string_view` parameter.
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

Pass a `connection_pool_options` object as the second argument to `create()` to configure limits, initialization, validation, [session reset](#resetting-sessions-on-checkout) and [maintenance notifications](#maintenance-notifications). The pool stores the options for its lifetime.

### Migrating derived pools

`connection_pool` is now final. Existing calls to `create( info )` and `create( info, options )` are unchanged.
Replace `create< my_pool >( info )` with `create( info, options )` and store the resulting shared pointer in your application class.

- Use [connection limits](#connection-limits) to bound capacity, [`initialize`](#initializing-new-connections) to configure new sessions and [`validate`](#custom-validation) to reject connections.
- Keep scheduling and retries in the application. Use [`try_borrow()` and `add_connection()`](#application-managed-creation) to separate checkout from creation.
- The virtual `v_create()` factory is gone. Each pool uses its own connection string. Applications that select different endpoints or credentials can select a pool before checkout.

`shared_from_this()` and `weak_from_this()` now refer to `tao::pq::connection_pool` directly.
Use `connection()` for checkout. The former internal base class and its `get()` method are gone, so all checkout paths apply the pool's configuration and validation.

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

### Initializing new connections

Use `initialize` to configure each new PostgreSQL session before its first checkout.
For example, prepare the same statements on every connection so that any borrower can execute them.

```c++
using namespace tao::pq::literals;

tao::pq::connection_pool_options options;
options.initialize = []( tao::pq::connection& c ) {
   c.prepare( "find_user", "SELECT name FROM users WHERE id = $1" );
};

const auto pool = tao::pq::connection_pool::create( connection_info, options );
const auto name = pool->execute( "find_user"_prepared, 42 ).as< std::string >();
```

Creating the pool opens no connections. When checkout or `add_connection()` opens a new connection, the pool applies its timeout, polling callback and log handler, then calls `initialize`. With the default policy this happens only once per physical connection.
Each new connection must pass the [UTF-8 checks](Connection.md#creating-a-connection) before initialization.
If a check fails, the operation that opened the connection throws `tao::pq::connection_error`, releases the reserved slot and skips `initialize`.
Set `client_encoding=UTF8` in the connection string if needed. The initializer runs too late to correct an unsupported encoding.
The initializer can temporarily override these defaults. Before the first checkout, the pool clears notice and notification handlers and their saved exceptions and applies the checkout defaults. This applies equally to on-demand creation, including `pool->execute()`, and to connections opened with `add_connection()`.
PostgreSQL session state, including prepared statements, survives this reset.

The callback can execute SQL, use transactions and prepare statements. It runs synchronously outside the pool mutex and may run concurrently for different connections.
Capture configuration by value or ensure it remains valid and safe to read throughout the pool's lifetime.

Finish all operations and release transactions and other owners before returning. Follow the [callback ownership rules](#callback-ownership) and do not borrow recursively from the same pool.
Leave [libpq's nonblocking mode](Connection.md#underlying-connection-pointer) enabled. The pool checks [validity](#reuse-checks) after initialization.
If the initializer leaves the connection in blocking mode, the pool discards it and raises `tao::pq::error` before calling the custom validator.
The same rejection applies to an unsupported client encoding, an open transaction, an active pipeline, a retained shared owner or a call to `discard_on_return()` during initialization.

If initialization throws, the pool discards the connection and propagates the original exception without retrying.
A failed candidate never enters the idle pool. Discarding a connection cannot undo changes already committed to the database.
A later checkout can try again with a fresh connection.

Returning a connection leaves its [session state](#session-state) intact. With `session_reset::preserve`, initialization does not run again on reuse.
If a borrower deallocates a shared prepared statement or runs `DISCARD ALL`, subsequent borrowers of that session can encounter a missing statement.

### Resetting sessions on checkout

The pool copies or moves its options at creation. The reset policy is fixed for the pool's lifetime.
`session_reset` is available from `<tao/pq/session_reset.hpp>`. Stream insertion and `std::format` produce `preserve`, `discard_all` or `<unknown>` for an unrecognized value.
The underlying type changed to `std::uint8_t`. Rebuild the library and applications together when upgrading.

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
   c.prepare( "find_user", "SELECT name FROM users WHERE id = $1" );
};
const auto pool = tao::pq::connection_pool::create( connection_info, options );
```

A new session is initialized once before first use. This includes sessions created by `add_connection()`, even if they spend time in the idle pool before checkout.
**Return never runs reset SQL.** Session-level advisory locks, temporary objects and subscriptions can persist while the connection sits idle.
Release resources explicitly or use [`discard_on_return()`](#discard-on-return) if cleanup cannot wait for the next checkout.

On reuse, `connection()`, `connection_start()` and implicit checkouts such as `pool->execute()` follow these steps.

1. Apply the usual [reuse checks](#reuse-checks), including custom validation. Skip rejected candidates. A connection marked for discard never reaches reset.
2. Keep the candidate in [`processing`](#pool-statistics) and apply the checkout's client settings. Run [`DISCARD ALL`➚](https://www.postgresql.org/docs/current/sql-discard.html) outside a transaction on the same backend.
3. Check the command response and built-in connection invariants before running the initializer. The initializer can run repeatedly on the same connection. Use it to restore session defaults and prepared statements. Avoid unrelated side effects.
4. Check ownership and validate again, clear initializer callbacks and apply checkout defaults before delivering the connection. SQL and callbacks run outside the pool mutex.

A reset failure discards the candidate, releases capacity and propagates the exception without trying another session.
This includes SQL errors, transport errors, synchronous [polling timeouts](Timeouts.md#client-side-waits) and initializer exceptions.
An unexpected command response, retained owner or failed post-reset check raises a `tao::pq::error` or subclass.
The [logging callbacks](#pool-lifecycle-events) distinguish failure from abandonment. The pool cannot undo previously committed work.

`DISCARD ALL` restores PostgreSQL settings and session authorization, closes cursors, deallocates prepared statements, clears cached plans and sequence state, drops temporary tables, removes `LISTEN` subscriptions and releases session-level advisory locks.
It preserves the physical connection, authentication and creation timestamp. It cannot guarantee cleanup of arbitrary extension or native libpq state.
Notifications already sent to the old session can be processed during reset, before the next borrower installs handlers. Pool logging can observe them.
Use separate pools for different security contexts. To close every returned session, set `max_idle_connections` to zero.

### Custom validation

Use `validate` to apply additional checks. With no validation callback, only the [built-in checks](#reuse-checks) apply.

For example, to retire connections after 55 minutes, compare the current time with [`created_at()`](Connection.md#connection-age).

```c++
using namespace std::chrono_literals;

tao::pq::connection_pool_options options;
options.validate = []( const tao::pq::connection& c ) {
   return std::chrono::steady_clock::now() - c.created_at() < 55min;
};

const auto pool = tao::pq::connection_pool::create( connection_info, options );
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
For new connections, validation follows initialization. For idle connections, validation precedes application of checkout defaults. On return it runs after clearing the borrower's callbacks.

## Borrowing Connections

Choose how much work the caller should perform.

| Method | Uses idle connections | Can open a session | When capacity is unavailable |
| --- | --- | --- | --- |
| `connection()` | Yes | Yes, if needed | Throws `pool_exhausted` |
| [`connection(deadline)`](#checkout-with-a-deadline) | Yes | Yes, within the shared budget | Throws `pool_exhausted` while time remains |
| [`connection_start()`](#nonblocking-checkout) | Yes | Yes, with caller-managed socket waits | Throws `pool_exhausted` |
| `try_borrow()` | Yes, with `preserve` only | No | Returns an empty `shared_ptr` |
| `add_connection()` | No | Yes, exactly one per successful call | Returns `false` |

```c++
auto tao::pq::connection_pool::connection() -> std::shared_ptr< tao::pq::connection >;
auto tao::pq::connection_pool::connection( std::chrono::steady_clock::time_point deadline ) -> std::shared_ptr< tao::pq::connection >;
auto tao::pq::connection_pool::connection_start() -> tao::pq::connection_pool_attempt;
auto tao::pq::connection_pool::try_borrow() -> std::shared_ptr< tao::pq::connection >;
auto tao::pq::connection_pool::add_connection() -> bool;
```

`connection()` checks idle connections for reuse and opens a new connection if none is suitable.
Borrowing a second connection while holding the first can open another session, subject to the [connection limits](#connection-limits).

Each checkout copies the pool timeout and polling callback and shares the current logger before removing an idle entry or reserving capacity.
If copying the callback throws, the pool keeps its idle entries and the exception propagates.
Creation and session reset use the captured defaults for initialization. The borrower receives the same defaults even if the initializer changed them on the connection or the pool settings changed during checkout.

### Checkout with a deadline

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
const auto c = pool->connection( deadline );
```

The pool copies the absolute limit for this checkout. It covers idle selection, [establishment](Connection.md#connection-establishment-with-a-deadline), any `DISCARD ALL`, initialization, validation and handoff.
The returned connection keeps the same deadline for [subsequent work](Timeouts.md#one-deadline-for-a-request). Call `c->reset_deadline()` to end the limit after checkout.
A valid idle connection under `preserve` still requires no database round trip. A full pool without a reusable connection still throws `pool_exhausted` immediately.

* Timed establishment uses internal socket waits. It ignores libpq's `connect_timeout`, the pool timeout and the pool polling callback.
* Reset and synchronous SQL in `initialize` use the usual polling callback and the earlier of the operation timeout and the checkout deadline.
  During initialization, `deadline()` initially returns the checkout deadline. The initializer can shorten it. Setting a later deadline or calling `reset_deadline()` restores at most the checkout deadline.
  The original checkout deadline and pool defaults apply to the borrower.
* An already expired deadline throws `tao::pq::timeout_reached` before removing an idle entry or reserving a slot.
  Expiry during creation or reset discards the unfinished session, releases capacity and triggers the usual `create_failed` or `reset_failed` event.
  If a final callback consumes the remaining time after attachment, checkout throws and releases the healthy connection through the normal return path.
* A deadline cannot interrupt blocking work in libpq or application callbacks. The pool checks the time again after initialization and before returning.

Use [nonblocking checkout](#nonblocking-checkout) for caller-managed socket waits. The no-argument `connection()`, `try_borrow()` and `add_connection()` retain their existing behaviour.
Code taking the address of the overloaded `connection` member needs a target member function pointer type or a lambda.

### Nonblocking checkout

Use `pool->connection_start()` when the application drives socket waits. Call `poll()` **immediately**.
The [event-loop example](../example/event_loop/main.cpp) uses the [common polling protocol](Connection.md#polling-an-attempt) for both a new session and an idle checkout.
If checkout needs I/O, follow the [readiness and rearming rules](Connection.md#readiness-and-event-triggering) for each fresh interest.

```c++
auto checkout( tao::pq::connection_pool& pool, const pg_usec_time_t deadline )
   -> std::shared_ptr< tao::pq::connection >
{
   auto attempt = pool.connection_start();
   while( true ) {
      if( auto c = attempt.poll() ) {
         return c;
      }
      wait_for_socket( attempt.interest(), deadline );
   }
}
```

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

`connection_start()` captures the [checkout defaults](#borrowing-connections) when it starts the attempt.
Establishment uses neither the polling callback nor the pool timeout. Set your own deadline and abandon the attempt on expiry.
The [libpq limitations](Connection.md#nonblocking-connection-establishment) apply, including DNS lookups and ignored `connect_timeout`.
Initialization, validation, logging and maintenance callbacks still run synchronously on the calling thread.
One `connection_start()` call can inspect and discard every idle entry before starting a new connection. To [limit work per event-loop turn](Connection.md#buffered-data-and-fairness), set `max_idle_connections` and keep validation inexpensive.
In particular, SQL in an initializer can block the event loop both on creation and after reset. For slow initialization, consider [creating idle connections on a worker](#application-managed-creation).

Connection errors can surface from `connection_start()` or `poll()`. Initialization and validation follow the [same error rules](#initializing-new-connections) as synchronous checkout.
A failed creation releases its reservation without retrying. An empty result from `poll()` keeps the attempt pending.
Returning a connection or propagating an error from checkout consumes the attempt and releases its reference to the pool.
Calls on a consumed or moved-from attempt throw `std::logic_error`. Serialize access to each attempt.
Calling `poll()` or `interest()` recursively during `poll()` throws `std::logic_error` and leaves the outer call in control.

A move transfers ownership. The attempt keeps the pool alive until completion or abandonment. A running `poll()` retains the checkout state through callbacks, even if a callback moves or destroys the handle.
The returned [checkout](#ownership-and-return) holds only a weak reference to the pool.
Destroying or overwriting a pending attempt closes the connection and frees its slot, including during reset. No reset or rollback SQL is run by the destructor.
Destroying or overwriting a ready attempt returns its checkout through the usual reuse checks.

### Application-managed creation

`try_borrow()` requires `session_reset::preserve`. With `discard_all` it throws `std::logic_error` before inspecting the idle pool, even when the pool is empty or a fresh connection is available.
Use [`connection_start()`](#nonblocking-checkout) for caller-managed socket waits with reset enabled.

Use `try_borrow()` on request paths where establishing a connection would take too long.
It skips and discards invalid idle connections, applies the current checkout defaults to a valid connection and returns it.
If no valid idle connection is available, it returns an empty pointer even when the pool has room to grow.
It never waits for capacity, initiates a connection, runs the initializer or sends a query.
It still takes the pool mutex briefly and can run validation and logging callbacks.

```c++
if( const auto conn = pool->try_borrow() ) {
   // Use conn for this request.
}
else {
   // Defer the request or report that no connection is available.
}
```

Call `add_connection()` from startup code or an application-owned maintenance thread to open, initialize and validate one new connection synchronously.
Existing idle connections remain available to borrowers.
The method returns `true` once the new connection has entered the idle list. Another thread can immediately borrow it.
The pool starts no threads and performs no retries.

```c++
// One maintenance pass. Handle exceptions in the calling application.
pool->erase_invalid();
while( pool->size() < target_idle ) {
   if( !pool->add_connection() ) {
      break;
   }
}
```

An addition reserves both a total slot and an idle slot before opening the connection.
If either is unavailable, the call returns `false` without attempting creation. This includes a pool with `max_idle_connections` set to zero.
Pending additions count once in `creating` and do not appear in `idle` until ready.
A concurrent return or cleanup cannot use a reserved idle slot and can therefore discard a connection while an addition is pending.

Creation and initialization exceptions propagate to the caller. A failed validation raises `tao::pq::error`.
Failure releases both reservations. The pool clears client callbacks before storing the new connection, as it does on return.
[Prepared statements](#initializing-new-connections) and other session state survive.

Keep ordinary requests on `try_borrow()` if the application must control all connection creation.
Calling `connection()`, `connection_start()` or `pool->execute()` can still open a connection independently of the maintenance thread.

### Maintenance notifications

Set `connection_pool_options::on_change` to wake an application-owned maintenance thread when the pool changes.
For example, a single worker can use a shared flag to remember a wakeup that arrives before it starts waiting.

```c++
const auto pending = std::make_shared< std::atomic< bool > >( false );
tao::pq::connection_pool_options options;
options.on_change = [ pending ] {
   pending->store( true );
   pending->notify_one();
};
const auto pool = tao::pq::connection_pool::create( connection_info, options );

// In the worker, wait for a change and take a fresh snapshot.
pending->wait( false );
pending->store( false );
const auto state = pool->snapshot();
```

The callback runs after the pool updates its counts and releases its locks.
It runs synchronously on the thread performing the operation, which can be the thread releasing the last shared pointer to a connection.
Calls can overlap. Keep the callback thread-safe, short and nonblocking.
It may inspect `statistics()` or `snapshot()`. Do not modify the same pool recursively from the callback.
Avoid capturing a shared pointer to the pool in its own callback.

- Checkout, return, discard and successful addition trigger a notification.
- Nonblocking creation or reset triggers a notification when the attempt starts with a reserved slot and another on checkout, failure or abandonment.
- Failed creation also triggers a notification after releasing the reservations. Apply your retry deadline even when this wakes the worker.
- An empty checkout attempt, a capacity refusal or a cleanup pass that retains every connection produces no notification by itself.
- Changes within one operation can be combined. Other threads may already have changed the pool again when the callback runs.

Treat each wakeup as a reason to check current state. Do not rely on notification counts or ordering.
Time passing alone does not trigger a callback. For age-based replacement, arrange a timed wakeup as well, for example with a condition variable and a predicate protected by its mutex.
The application controls startup, shutdown and retry scheduling.

Maintenance notifications operate independently of logging. If the callback throws, the pool reports the exception through [`on_change_failed`](#pool-lifecycle-events) and preserves the original operation's result or exception.

### Ownership and return

The returned `std::shared_ptr` represents one checkout. Copies share that checkout.
Transactions also hold a shared pointer to their connection, so you can safely write the following.

```c++
const auto tr = pool->connection()->transaction();
tr->execute( "SET LOCAL search_path TO pg_catalog" );
// Further operations on tr use the same session.
tr->commit();
```

Saving the result of [`tr->connection()`](Transaction.md#accessing-the-connection) or `pipeline->connection()` retains the checkout even after commit, rollback or pipeline completion.
The connection returns to the pool when the last shared owner releases it.
A `std::weak_ptr` from that checkout expires at this point, even if a later borrower reuses the same connection.
A [cancellation handle](Connection.md#query-cancellation) created by a borrower also expires at this point. An unused handle does not keep the connection checked out.
Dispatch holds the checkout alive until the request finishes. If it releases the last owner, pool return and its callbacks can run on the cancelling thread.
Destroying the pool closes its idle connections. Borrowed connections remain usable and close when their last owner releases them.

`size()` counts idle connections and `empty()` tests whether that count is zero.
`borrowed()` counts each connection on loan once, even when several owners share it.
The count includes connections held by ready checkout attempts. It excludes connections being created, validated, reset or returned.
These observations can change between calls in a multithreaded application. Use [`statistics()`](#pool-statistics) when you need several counts from the same instant.

**Migration** — Replace `pool->attached()` with `pool->borrowed()`. The count has the same meaning.

### Discard on return

Call [`discard_on_return()`](Connection.md#discard-on-return) before making session changes that should never reach another borrower.
Marking the connection first also covers exceptions during subsequent operations.

```c++
{
   const auto conn = pool->connection();
   conn->discard_on_return();
   conn->execute( "SET search_path TO tenant_a" );
   // Use this session for tenant-specific work.
}
```

Marking a connection performs no database operation and leaves current transactions and other shared owners free to continue using it.
The mark is permanent for that connection. Repeated calls have the same effect as one call.
The connection still occupies a borrowed slot until its last owner releases it, including any transaction holding the connection.
The pool then closes the connection through its normal discard path, skipping the custom validation callback.
The `release` and `discard` logging events run during return. The maintenance notification follows once the slot is free.
Marking alone triggers no notification.

**Migration** — `connection_pool::attach()` and `connection_pool::detach()` have been removed.
Replace `connection_pool::detach( conn )` with `conn->discard_on_return()` when the goal is to prevent reuse.
If you previously transferred connections between pools, borrow from the destination pool so its connection settings, initialization and limits apply.

### Pool statistics

Use `statistics()` to read all counts together. The returned `tao::pq::connection_pool_statistics` is an independent snapshot taken under the pool mutex.
You can also call it from an initialization, validation or logging callback.

```c++
const auto stats = pool->statistics();
std::clog << stats.idle << " idle, " << stats.borrowed << " borrowed, "
          << stats.creating << " opening, " << stats.processing << " being checked or returned, "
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
A checkout reserves a slot in the same critical section in which it finds the idle list empty.
The pool releases that slot on failure or transfers it to `borrowed` on success.
Returning a connection moves its slot from `borrowed` to `processing` until the pool stores or discards it.
A connection marked for discard still counts toward the total until disposal finishes.

The snapshot does not reserve anything for the caller. Counts may change as soon as the call returns.
The pool checks the total limit and reserves a new slot together under the same mutex.

### Idle connection ages

Use `snapshot()` when a maintenance decision depends on both pool counts and the ages of idle connections.
It copies the statistics and the [creation timestamp](Connection.md#connection-age) of each idle connection under the same lock.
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

### Reuse checks

See [Recovery](Error-Handling.md#recovery) for when to discard a checkout and how to assess the outcome of an interrupted command.

The pool checks new connections before lending them. It checks existing connections on return, before reuse and during [cleanup](#cleanup).
After a [transport failure](Error-Handling.md#transport-failures), the native connection is already closed. The checkout still occupies a slot until its last owner releases it, including any transaction or attempt that retains it. The pool then discards it.

It discards a connection if any of the following conditions hold.

- The connection was marked with [`discard_on_return()`](#discard-on-return).
- libpq reports a transaction status other than idle. This includes an active command, an open or failed transaction, and an unknown status.
- taoPQ still holds a [provisional result](Transaction.md#nonblocking-result-retrieval), even if libpq reports an idle connection.
- Pipeline mode is still enabled.
- libpq is in blocking mode. The pool checks `PQisnonblocking()` and discards the connection without attempting to restore the mode.
- libpq reports a `client_encoding` other than `UTF8` or cannot report it. The pool discards the connection without attempting to restore the encoding.
- The last query outside a pipeline left single-row or chunked mode set. Even after all results have been read, taoPQ [rejects pipeline entry](Transaction.md#opening-a-pipeline-after-streaming) on that connection. Finish a regular query on the same connection before returning it to make it eligible for reuse.

For example, `pool->execute( "BEGIN" )` leaves a transaction open when the temporary connection is released, so the pool discards it.
Use a [transaction](Transaction.md) to keep related statements on one connection.

The built-in checks inspect local state without querying the server. Only connections that pass them reach the [validation callback](#custom-validation).
Keep `client_encoding` set to `UTF8` throughout a checkout. The pool cannot detect a change while the connection is borrowed.
An idle connection can still fail on its next operation.
If the pool cannot allocate storage for a returned connection, it discards it.

### Callback Ownership

The pool follows the same [callback getter ownership rules](Connection.md#callback-getter-ownership) as a connection.
A reference from `poll_callback()` observes changes to the pool default. A snapshot from `log_handler()` keeps the selected logger alive.
Follow the [thread safety rules](#thread-safety) when changing pool defaults.

The pool restores the default [error verbosity and context visibility](Connection.md#error-verbosity-and-context) after initialization and when a borrower returns a connection.
Native [protocol tracing](Connection.md#native-protocol-tracing) is outside this cleanup. Disable it before releasing a borrowed connection.

The pool clears the [connection deadline](Connection.md#timeouts) on return under both session reset policies.
Each borrower starts with the deadline supplied at checkout, or none by default. Deadlines set by the initializer do not carry over.
Each checkout applies the pool's current operation timeout, copies its polling callback and shares its log handler. These defaults also apply to statements executed through `pool->execute()`.
To include checkout in [one request deadline](Timeouts.md#one-deadline-for-a-request), pass it to [`connection(deadline)`](#checkout-with-a-deadline) or drive a [nonblocking checkout](#nonblocking-checkout).

You can override these defaults on a borrowed connection. A transaction that holds the connection keeps its callbacks active. On return, the connection releases its log handler, polling callback and all notice and notification handlers. It also clears their saved exceptions. Install application handlers each time you borrow a connection.
Use the pool's `log->connection.notice` callback for [server notices and warnings](Connection.md#server-notices-and-warnings) across checkouts, including `pool->execute()`. Retrieve any saved notice exception before returning a borrowed connection.
If a handler releases the last external owner during explicit notification delivery, the connection stays checked out until delivery finishes or unwinds.
An exception from that handler still propagates to the caller. The next borrower inherits neither the handlers nor any saved exception, even when reusing the same PostgreSQL session.
The session's [`LISTEN` subscriptions](#session-state) can still be active.

A [notification handler snapshot](Connection.md#handling-messages) retained by the borrower keeps the callable and its captures alive without registering it on the next checkout.

`add_connection()` and `erase_invalid()` keep the pool alive through cleanup, maintenance notifications and failure logging, even if a callback releases the last external owner.
This guarantee also applies when the operation throws. Keep any objects captured by reference alive until the callbacks finish.

In `initialize`, `validate` and pool lifecycle logging callbacks, use the supplied connection only during the callback. Do not retain a reference, raw pointer, shared pointer or weak pointer to it. This restriction includes cancellation handles created inside these callbacks. A weak pointer obtained during initialization or validation can still refer to the connection during another user's checkout.

For a callback installed by a borrower, use a `std::weak_ptr` obtained from that checkout if the callback needs to refer back to the connection. It expires when the last owner releases the checkout. Capturing a shared pointer to the connection creates an ownership cycle that prevents its return to the pool.

A [saved notification exception](Connection.md#ownership-of-saved-notification-exceptions) that owns the connection can also keep it checked out indefinitely.
The pool can clear pending exceptions only once the connection is returned. Take the exception before releasing the checkout and avoid retaining the connection in the exception itself.

### Pool-Wide Logging

The same [logging exception policy](Connection.md#logging) applies to pool-wide and connection-specific handlers.

Logging is disabled by default. Call `pool->set_log_handler(log)` with a configured `std::shared_ptr<const tao::pq::log>` to enable it. The pool retains the handler until you replace it, call `pool->reset_log_handler()`, or destroy the pool. Changes apply to subsequent borrows. Connections already in use keep their current handler.

To customize logging for one borrow, install a separate handler with `connection->set_log_handler()` or disable logging with `connection->reset_log_handler()`. The pool shares the installed logger with borrowers. Never modify it through a retained mutable alias.

The pool owns its logger, so capturing `pool` by value in one of its callbacks creates an [ownership cycle](Connection.md#avoiding-ownership-cycles). Pool lifecycle callbacks already receive the pool by reference. For a connection callback that also needs the pool, capture a `std::weak_ptr` by value. A borrowed connection can outlive the pool, so check the result of `lock()` before using it.

```cpp
auto log = std::make_shared< tao::pq::log >();
log->connection.timeout = [ weak_pool = std::weak_ptr{ pool } ]( const auto& ) {
   if( const auto owner = weak_pool.lock() ) {
      std::clog << "Connections on loan at timeout: " << owner->borrowed() << '\n';
   }
};
pool->set_log_handler( std::move( log ) );
```

### Pool Lifecycle Events

Install callbacks on `log->connection_pool` to trace the pool itself. A connection-specific logger override only affects operations on that connection.

| Callback | When it runs |
| --- | --- |
| `create.before` | After reserving a slot in `creating`, before attempting to open a connection. |
| `create.result` | After initialization and validation succeed. For synchronous and nonblocking checkout the slot has moved to `borrowed`. For `add_connection()` it is still in `creating` until the callback finishes. |
| `create_failed` | After releasing the failed creation reservation. Use `std::current_exception()` to inspect the exception before taoPQ rethrows it. |
| `create_abandoned` | After closing a pending connection and releasing its reservation on destruction or move assignment. Abandonment does not emit `create_failed`. |
| `reset.before` | After selecting a reusable session, before applying client settings and submitting `DISCARD ALL`. The slot is in `processing`. |
| `reset.result` | After reset, initialization and validation succeed and the slot moves to `borrowed`, before `borrow`. |
| `reset_failed` | After discard and capacity release. Inspect `std::current_exception()` before the exception propagates. |
| `reset_abandoned` | After discard and capacity release when a pending reset is abandoned. No `reset_failed` is emitted. |
| `borrow` | After applying defaults to a new or reused connection. |
| `release` | After the last borrower releases the connection and the slot moves to `processing`, before clearing callbacks and checking whether it can be reused. |
| `on_change_failed` | When the maintenance callback throws. Inspect the exception using `std::current_exception()`. |
| `validation_failed` | When the validation callback throws. Inspect the exception using `std::current_exception()`. Returning `false` skips this event. |
| `discard` | When a marked connection is returned, on reset failure or abandonment, when initialization fails or a connection fails validation during creation, on return, on checkout, or during `erase_invalid()`, or when the pool cannot store a connection because of the idle limit or an allocation failure. |

Every callback receives a `const tao::pq::connection_pool&`. All except `create.before`, `create_failed`, `create_abandoned`, `reset_failed`, `reset_abandoned` and `on_change_failed` also receive a `const tao::pq::connection&`. Use these references only during the callback. Callbacks run outside the pool's locks, so they can inspect [pool statistics](#pool-statistics).

An exhausted checkout or an addition refused for lack of capacity emits no `create` or `create_failed` events.
A successful `add_connection()` emits `create.before` and `create.result` without `borrow` or `release`.
A successful `try_borrow()` emits `borrow` and the usual `release` when the last owner lets go.
A checkout uses one logger for creation, reset and borrowing. The connection logger also observes the reset SQL. Release and discard each use the pool's current logger. A failed initialization or rejected new connection emits `discard` followed by `create_failed`, without `borrow` or `release`. An invalid return emits both `release` and `discard`. Destroying the pool does not emit discard events for idle connections. Connections that outlive the pool no longer report lifecycle events.

### Session State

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

**Sharing a pool across identities** can expose one user's data or privileges to another.
Use separate pools for different security contexts unless your application reliably isolates session state, including on error paths.

## Executing Statements

You can [execute statements](Statement.md) on a connection pool directly, which is equivalent to borrowing a temporary connection (as if calling the `connection()`-method) and executing the statement on that [connection](Connection.md).
After the statement was executed, the temporary connection is returned to the pool.

`connection_pool::execute()` validates SQL, copies [string views](Statement.md#string-views) and takes a snapshot of each [dynamic parameter list](Statement.md#dynamic-parameters) before checkout.
It borrows ordinary parameter arguments during checkout and converts them only after the transaction checks succeed.
Keep [borrowed SQL text](Statement.md#statement-types) and [prepared statement identifiers](Statement.md#prepared-statements) unchanged throughout the call, including during initialization.
A prepared name resolves on whichever session the pool lends for that call. Use [initialization](#initializing-new-connections) to provide the same definition on every session, or borrow a single connection for both preparation and execution.
A missing name raises `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`). This `execute()` call never retries on a different session.

For a replayable unit of work, [`pool->retry_transaction()`](Transaction.md#retrying-transactions) borrows a connection for each attempt and releases it before the retry callback.
With a [retry deadline](Transaction.md#one-deadline-across-attempts), every attempt passes the same time point to [checkout](#checkout-with-a-deadline). Time spent in the retry callback counts even while no connection is borrowed.
The next attempt can use a different session. Pool exhaustion, reset errors, initialization errors and validation failures propagate without retry.

## Cleanup

Call `erase_invalid()` to apply the [reuse checks](#reuse-checks) to idle connections. Borrowed connections are unaffected. The pool runs no background cleanup thread. Cleanup checks one idle connection at a time. While it is being checked, that connection is temporarily unavailable and excluded from `size()`. Concurrent checkouts and returns can change which connections a cleanup pass examines.

```c++
void tao::pq::connection_pool::erase_invalid();
```

## Customizable `poll()`-callback

The default implementation for polling uses `poll()` or `WSAPoll()`, depending on your system.
This callback can be customized to support other I/O frameworks, e.g. Boost.Asio.

`poll_callback()` returns a const reference to the pool’s default polling callback. [Copy the function](Connection.md#callback-getter-ownership) to keep the current callback after replacement, reset or destruction of the pool.

```c++
auto poll_callback() const noexcept
   -> const std::function< tao::pq::poll::callback >&;
```

The pool stores the supplied function by value. These operations are non-throwing, though constructing or copying the argument can throw before the setter runs.

```c++
void set_poll_callback( std::function< tao::pq::poll::callback > poll_cb ) noexcept;
void reset_poll_callback() noexcept;
```

Calling `reset_poll_callback()` or passing `{}`, `nullptr` or an empty `std::function` to `set_poll_callback()` restores the built-in poller for future checkouts.
Each checkout copies the pool default at startup, including when reusing an idle connection. Changing the default leaves existing checkouts and pending nonblocking checkout attempts unchanged.

Resetting the callback [on a borrowed connection](Connection.md#customizable-poll-callback) selects the built-in poller for that checkout, even if the pool has a custom default.
Returning the connection releases its callback. The next checkout applies the pool's current default.

## Thread Safety

Each checkout follows the [connection access rules](Connection.md#thread-safety). Borrow separate connections for concurrent commands.

Multiple threads can borrow, return or add connections simultaneously.
You can also call the `erase_invalid()`-method at any time.
Set pool-wide timeout and polling options before concurrent use, or synchronize changes with `connection()`, `connection_start()`, `execute()`, `try_borrow()`, `add_connection()` and the corresponding getters.
You can read, replace or reset the pool logger concurrently. `log_handler()` returns a shared pointer by value. Configure the logger before installing it and ensure its callbacks are thread-safe.

Internally, the connection pool uses a [mutex➚](https://en.cppreference.com/w/cpp/thread/mutex) to serialize the above operations, with as little work as possible performed within the [critical sections➚](https://en.wikipedia.org/wiki/Critical_section).

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
