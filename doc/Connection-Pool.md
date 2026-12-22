# Connection Pool

Opening a new connection to the database server involves several time-consuming steps: establishing a physical channel (a socket or named pipe), performing the initial server handshake, negotiating encryption if SSL is enabled, parsing the connection string, authenticating with the server, and more.

In practice, most applications use only one or a few different configurations for connections.
This means that during application execution, many identical connections will be repeatedly opened and closed.
To minimize the cost of opening connections, taoPQ provides connection pools.

Connection pools reduce the number of times new connections must be opened.
They keep a set of active connections alive and borrow them to the application on demand.
When a connection is not in use, the pool retains ownership of it.

If the last query outside a pipeline used single-row or chunked mode, the pool discards the connection on return.
Even after all results have been read, libpq can carry that mode into the next borrower's first pipelined query.
Running a regular query on the same connection before returning it clears the setting and allows reuse.

## Synopsis

```c++
namespace tao::pq
{
   namespace internal
   {
      class zsv;  // zero-terminated string view
   }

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

   class connection_pool
   {
   public:
      // create a new connection pool
      template< typename T = connection_pool >
      static auto create( const std::string_view connection_info )
         -> std::shared_ptr< T >;

      // non-copyable, non-movable
      connection_pool( const connection_pool& ) = delete;
      connection_pool( connection_pool&& ) = delete;
      void operator=( const connection_pool& ) = delete;
      void operator=( connection_pool&& ) = delete;

      virtual ~connection_pool() = default;

      // timeout handling
      auto timeout() const noexcept
         -> const std::optional< std::chrono::milliseconds >&;

      void set_timeout( const std::chrono::milliseconds timeout ) noexcept;
      void reset_timeout() noexcept;

      // customizable poll()-callback
      auto poll_callback() const noexcept
         -> const std::function< tao::pq::poll::callback >&;

      void set_poll_callback( std::function< tao::pq::poll::callback > poll_cb ) noexcept;
      void reset_poll_callback();

      // default log handler
      auto log_handler() const noexcept
         -> std::shared_ptr< const pq::log >;
      void set_log_handler( std::shared_ptr< const pq::log > log ) noexcept;
      void reset_log_handler() noexcept;

      // borrow a connection
      auto connection()
         -> std::shared_ptr< pq::connection >;

      // direct statement execution
      template< typename... As >
      auto execute( const internal::zsv statement, As&&... as )
      {
         return connection()->execute( statement, std::forward< As >( as )... );
      }

      // checks whether the pool contains idle connections
      auto empty() const noexcept
        -> bool;

      // number of idle connections
      auto size() const noexcept
        -> std::size_t;

      // number of borrowed connections
      auto attached() const noexcept
        -> std::size_t;

      // cleanup
      void erase_invalid();
   };
}
```

:point_up: Note that `tao::pq::internal::zsv` is explained in the [Statement](Statement.md) chapter.

## Creating Connection Pools

A connection pool is created by calling `tao::pq::connection_pool`'s static `create()`-method.

```c++
template< typename T = tao::pq::connection_pool >
auto tao::pq::connection_pool::create( std::string_view connection_info )
    -> std::shared_ptr< T >;
```

It takes a mandatory parameter, the [connection string➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-CONNSTRING), that is used when new connections are opened by the pool.

To configure the default polling function, call [`set_poll_callback()`](#customizable-poll-callback) on the pool.

## Borrowing Connections

When you need a connection, you simply call the `connection()`-method.

```c++
auto tao::pq::connection_pool::connection()
    -> std::shared_ptr< tao::pq::connection >;
```

This will either open a new connection when the pool is empty, or return a reused connection from the pool.
As long as you retain the returned shared pointer, the connection is yours to use.
When the last shared pointer is destroyed or assigned another value, the connection is returned to the pool.

### Callback Ownership

Each borrowed connection receives a copy of the pool's current polling callback and shares the pool's current log handler. Both defaults also apply to statements executed through `pool->execute()`.

You can override either default on a borrowed connection. A transaction that holds the connection keeps its callbacks active. On return, the connection releases its log handler, polling callback and all notification handlers. Install notification handlers each time you borrow a connection.

Use a `std::weak_ptr` if a callback needs to refer back to its connection. Capturing a shared pointer to the connection creates an ownership cycle that prevents its return to the pool.

### Pool-Wide Logging

The same [logging exception policy](Connection.md#logging) applies to pool-wide and connection-specific handlers.

Logging is disabled by default. Call `pool->set_log_handler(log)` with a configured `std::shared_ptr<const tao::pq::log>` to enable it. The pool retains the handler until you replace it, call `pool->reset_log_handler()`, or destroy the pool. Changes apply to subsequent borrows. Connections already in use keep their current handler.

To customize logging for one borrow, install a separate handler with `connection->set_log_handler()` or disable logging with `connection->reset_log_handler()`. The pool shares the installed logger with borrowers. Never modify it through a retained mutable alias.

The pool owns its logger, so capturing `pool` by value in one of its callbacks creates an [ownership cycle](Connection.md#avoiding-ownership-cycles). Pool lifecycle callbacks already receive the pool by reference. For a connection callback that also needs the pool, capture a `std::weak_ptr` by value. A borrowed connection can outlive the pool, so check the result of `lock()` before using it.

```cpp
auto log = std::make_shared< tao::pq::log >();
log->connection.timeout = [ weak_pool = std::weak_ptr{ pool } ]( const auto& ) {
   if( const auto owner = weak_pool.lock() ) {
      std::clog << "Connections on loan at timeout: " << owner->attached() << '\n';
   }
};
pool->set_log_handler( std::move( log ) );
```

### Pool Lifecycle Events

Install callbacks on `log->connection_pool` to trace the pool itself. A connection-specific logger override only affects operations on that connection.

| Callback | When it runs |
| --- | --- |
| `create.before` | Before the pool attempts to open a connection. |
| `create.result` | After successful creation, before applying borrower defaults. |
| `create_failed` | When creation throws after `create.before`, taoPQ calls `create_failed` instead of `create.result`. Use `std::current_exception()` to inspect the exception before taoPQ rethrows it. |
| `borrow` | After applying defaults to a new or reused connection. |
| `release` | When the last borrower releases the connection, before clearing callbacks and checking whether it can be reused. |
| `discard` | When a connection fails validation on return, on checkout, or during `erase_invalid()`, or when the pool cannot store a returned connection. |

Every callback receives a `const tao::pq::connection_pool&`. All except `create.before` and `create_failed` also receive a `const tao::pq::connection&`. Use these references only during the callback. Callbacks run outside the pool's locks, so they can inspect `size()` and `attached()`.

A checkout uses one logger for creation and borrowing. Release and discard each use the pool's current logger. An invalid return emits both `release` and `discard`. Destroying the pool does not emit discard events for idle connections. Connections that outlive the pool no longer report lifecycle events.

### Session State

A reused connection retains its PostgreSQL session, including prepared statements, temporary tables, and session settings. Use `SET LOCAL` for settings that apply only to the current transaction.

PostgreSQL `LISTEN` subscriptions also persist. Clearing a C++ handler leaves the subscription active, so a later borrower can receive notifications for that channel. Call `unlisten()` before returning the connection if the subscription should end with the borrow.

## Executing Statements

You can [execute statements](Statement.md) on a connection pool directly, which is equivalent to borrowing a temporary connection (as if calling the `connection()`-method) and executing the statement on that [connection](Connection.md).
After the statement was executed, the temporary connection is returned to the pool.

`connection_pool::execute()` accepts SQL strings only. To use a [prepared statement](Statement.md#prepared-statements), borrow one connection for both preparation and execution.
A statement prepared in one session can be missing or have a different definition in another.

## Cleanup

The connection pool accepts only connections with an `idle` PostgreSQL transaction status and pipeline mode switched off. It checks both conditions when a connection is returned and when it is borrowed again.

In some environments you may need to periodically clean up the connection pool to discard connections that are no longer valid.
To do so, call the `erase_invalid()`-method, which checks the status of each pooled connection and discards the invalid ones.

```c++
void tao::pq::connection_pool::erase_invalid();
```

## Customizable `poll()`-callback

The default implementation for polling uses `poll()` or `WSAPoll()`, depending on your system.
This callback can be customized to support other I/O frameworks, e.g. Boost.Asio.

`poll_callback()` returns a const reference to the pool’s default polling callback. Copy it if you need to keep the current callback after replacement, reset, or destruction of the pool.

```c++
auto poll_callback() const noexcept
   -> const std::function< tao::pq::poll::callback >&;
```

Setting the default `poll()`-callback for borrowed connections is done by calling the `set_poll_callback()`-method.

```c++
void set_poll_callback( std::function< tao::pq::poll::callback > poll_cb ) noexcept;
```

To revert the current default `poll()`-callback for borrowed connections to the built-in default, call the `reset_poll_callback()`-method.

```c++
void reset_poll_callback();
```

## Thread Safety

Multiple threads can borrow or return connections simultaneously.
You can also call the `erase_invalid()`-method at any time.
Set pool-wide timeout and polling options before concurrent use, or synchronize changes with calls to `connection()` and the corresponding getters.
You can read, replace or reset the pool logger concurrently. `log_handler()` returns a shared pointer by value. Configure the logger before installing it and ensure its callbacks are thread-safe.

Internally, the connection pool uses a [mutex➚](https://en.cppreference.com/w/cpp/thread/mutex) to serialize the above operations, with as little work as possible performed within the [critical sections➚](https://en.wikipedia.org/wiki/Critical_section).

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
