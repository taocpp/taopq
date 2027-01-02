# Notices and notifications

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use a **notice** handler for server diagnostics and **notification** handlers for LISTEN/NOTIFY messages.
Use [synchronous handlers](Callbacks.md#callbacks-and-coroutines) for both. Returning a task silently discards it.
The two delivery mechanisms have separate callbacks and saved exceptions. See [callback ownership and reentrancy](Callbacks.md).

| Task | Connection methods | Important notes |
|---|---|---|
| Collect diagnostics | [`set_notice_handler()`](#server-notices-and-warnings) | Independent of query success |
| Receive events | [`set_notification_handler()`](#per-channel-handlers), [`listen()`](#channel-names) | Register before subscribing |
| Publish an event | [`notify()`](#sending-messages) | Optional payload |
| Stop listening | [`unlisten()`](#channel-names), [`reset_notification_handler()`](#per-channel-handlers) | Remove both subscription and handler |
| Process events | [`dispatch_notifications()`, `read_and_dispatch_notifications()`](#asynchronous-notifications) | Keep the connection alive |

[Receive a notification](#receiving-a-notification) · [Delivery order](#notification-delivery-order) · [Handler exceptions](#ownership-of-saved-notification-exceptions)

## Server Notices and Warnings

PostgreSQL can send informational messages and warnings even when a command succeeds.
For example, `DROP TABLE IF EXISTS` can report that it skipped a missing table.
Use a connection's notice handler to collect these messages independently of query results and `LISTEN`/`NOTIFY` channels.

Here `c` is a connection handle.

<details class="custom-block details">
<summary><code>c-&gt;set_notice_handler(handler) → void</code></summary>

```c++
[[nodiscard]] auto notice_handler() const noexcept
   -> std::shared_ptr<
      const std::function< void( const pq::notice& ) > >;
void set_notice_handler(
   std::function< void( const pq::notice& ) > handler );
void set_notice_handler(
   std::same_as< std::shared_ptr< const notice_callback > >
      auto snapshot ) noexcept;
void reset_notice_handler() noexcept;
[[nodiscard]] auto take_notice_exception() noexcept
   -> std::exception_ptr;
```

</details>

The connection owns the installed function. `notice_handler()` returns a shared snapshot of it, or an empty pointer if none is installed.
Pass that snapshot directly to `set_notice_handler()` to restore the same callable and its mutable state without copying the function or allocating.
The snapshot overload accepts exactly the type returned by `notice_handler()`. The private alias `notice_callback` denotes the function type shown in the getter.

To remove the registration, call `reset_notice_handler()` or `set_notice_handler( {} )`. Passing an empty snapshot or one pointing to an empty function has the same effect.
`take_notice_exception()` retrieves and clears the saved exception.

```c++
struct notice
{
   std::string message;
   std::optional< std::string > sqlstate;
   sql_diagnostics diagnostics;
};
```

This helper temporarily replaces any existing handler while running trusted SQL synchronously. Start with no pending notice exception.

> [!WARNING]
> The temporary handler borrows `messages`. Restore the previous registration on **both** exit paths before the vector dies.

If execution fails, rethrow that exception first. A simultaneous notice failure remains available via `take_notice_exception()`.

<!-- source: test/integration/notices.cpp -->
```c++
auto collect_notices( tao::pq::connection& c,
                      const std::string& sql )
   -> std::vector< tao::pq::notice >
{
   std::vector< tao::pq::notice > messages;
   const auto previous = c.notice_handler();
   c.set_notice_handler(
      [ &messages ]( const tao::pq::notice& n ) {
         messages.push_back( n );
      } );

   try {
      c.execute( sql );
   }
   catch( ... ) {
      c.set_notice_handler( previous );
      throw;
   }
   c.set_notice_handler( previous );

   if( auto failure = c.take_notice_exception() ) {
      std::rethrow_exception( failure );
   }
   return messages;
}
```

For example, `collect_notices( *connection, "DO $$ BEGIN RAISE WARNING 'check input'; END $$" )` returns copies of the notices delivered during that call.

The callback borrows the notice for the duration of the call. A copy owns all its data and survives connection destruction or pool reuse.

* `message` contains libpq's formatted message, including any trailing newline.
* `sqlstate` contains the SQLSTATE when supplied.
* `diagnostics` uses the same [diagnostic fields](Error-Handling.md) as `sql_error`. Use `severity` for the nonlocalized level, `message_primary` for the main text and `detail` and `hint` for additional information. Individual fields can be absent.

Installing a new function by value can allocate. If registration fails, the previous handler remains installed.
A snapshot survives replacement. Keep referenced captures alive through the last invocation.
Avoid ownership cycles through callbacks or saved exceptions that hold the connection.

With no handler or notice logger, [libpq processes notices normally](https://www.postgresql.org/docs/current/libpq-notice-processing.html), writing to standard error by default.
Either registration replaces that output during taoPQ input processing. PostgreSQL's `client_min_messages` setting still applies.
taoPQ copies each notice while libpq processes input and delivers the batch in order as soon as the native call returns.
This can happen during polling, result retrieval, COPY, pipeline processing or commit. There is no separate queue to drain or guaranteed association with a particular result.

For each notice taoPQ selects the handler, calls `log->connection.notice` if installed, then calls the selected handler.
Handler changes affect the next notice. If the handler unregisters itself and no notice logger is installed, remaining notices already captured in that batch go to standard error.
The [same connection restrictions](#using-a-connection-during-notification-delivery) as for notification handlers apply.
Keep active objects and borrowed buffers alive and unchanged through the operation. Use another connection for SQL in a callback.

If copying a notice fails, taoPQ skips that notice. If a handler throws, delivery continues with subsequent notices.
The connection saves the first such exception until `take_notice_exception()` returns it and clears the slot.
An empty pointer means no failure is pending. Resetting the handler leaves this slot intact.
Logger exceptions are ignored. These failures do not change the command or commit outcome, mask a SQL error or affect `take_notification_exception()`.

Capture covers taoPQ's SQL and COPY input processing after connection establishment.
Startup messages, direct libpq calls and native large object operations use libpq's own processing.
A custom receiver installed through `PQsetNoticeReceiver` takes precedence over taoPQ.
Native results can inherit the temporary receiver without retaining a connection or handler. A diagnostic generated later by accessing such a result through libpq goes to standard error.
Avoid reentering libpq from native hooks while it is processing input.

## Notification Framework

```c++
[[nodiscard]] auto channel() const noexcept -> const char*;
[[nodiscard]] auto payload() const noexcept -> const char*;
[[nodiscard]] auto underlying_raw_ptr() const noexcept
   -> const PGnotify*;
```

`notification::channel()` and `payload()` return borrowed, NUL-terminated strings as `const char*`.
`underlying_raw_ptr()` returns a borrowed `const PGnotify*`. Use `n.underlying_raw_ptr()->be_pid` to identify the sending backend.
These accessors are `noexcept`. Copy the text during delivery if you need it later. The notification object cannot be copied or moved.

PostgreSQL provides a simple [interprocess communication mechanism➚](https://www.postgresql.org/docs/current/sql-notify.html) for a collection of applications accessing the same database.

### Receiving a notification

Use two connections to the same database. The listener registers a handler and subscribes before the sender publishes a message.
An idle listener must process incoming data before its handler runs.

To run the [complete example](../example/listen_notify/main.cpp), follow the [tutorial build instructions](Getting-Started.md#build-and-run) with target `taopq_example_listen_notify` and test name `listen_notify`.

Both connections use the same connection string `info`. The example includes the listener's backend PID in the channel name so concurrent runs use different channels.
The five-second deadline covers the wait for delivery. The [socket helper](../example/attempt.hpp) throws on timeout or a failed wait.

<!-- source: example/listen_notify/main.cpp -->
```c++
bool ready = false;
const auto listener = tao::pq::connection::create( info );
const auto sender = tao::pq::connection::create( info );

const auto pid = listener->backend_pid();
const auto channel = "report_" + std::to_string( pid );

listener->set_notification_handler(
   channel,
   [ &ready ]( const tao::pq::notification& n ) {
      const std::string_view payload = n.payload();
      if( payload == "ready" ) {
         ready = true;
      }
   } );

listener->listen( channel );
sender->notify( channel, "ready" );

const auto deadline = PQgetCurrentTimeUSec() + 5'000'000;

// Dispatch messages already buffered by libpq before waiting.
listener->dispatch_notifications();
while( !ready ) {
   wait_for_socket(
      { listener->socket(), true, false }, deadline );
   listener->read_and_dispatch_notifications();
}
```

If the expected message is still missing, wait for readability and call `read_and_dispatch_notifications()`.
Readability alone does not establish that the expected message arrived. Check the flag after each dispatch and keep the original deadline.

The handler runs synchronously during dispatch. Declaring `ready` before the listener keeps the flag alive until the listener releases the handler.
The example closes both connections on scope exit. If you keep the listener, [unsubscribe and release the handler](#handling-messages) when finished.

During queries, taoPQ [delivers notifications automatically](#asynchronous-notifications) and saves handler exceptions for later retrieval.
Explicit dispatch propagates handler exceptions to the caller.

### Channel names

<details class="custom-block details">
<summary><code>c-&gt;listen(channel), c-&gt;unlisten(channel) → void</code></summary>

```c++
template< text_type C >
void listen( C&& channel );
template< text_type C >
void unlisten( C&& channel );
```

</details>

Pass the channel name as text without SQL quoting. Names are case sensitive and may include spaces, punctuation, double quotes and non-ASCII characters.
Use the same spelling for registration, subscription and sending. For example, `"select"` and `"SELECT"` are distinct channels, even though both spell a SQL keyword.
taoPQ quotes the identifier for `listen()` and `unlisten()`. Pass embedded double quotes as part of the name without doubling them for SQL.

```c++
constexpr std::string_view channel = R"(Order "Updates")";
listener->set_notification_handler( channel, handler );
listener->listen( channel );
sender->notify( channel, "ready" );
```

Both the global and matching channel handlers see `Order "Updates"` in `channel()` and `ready` in `payload()`.
Similarly, `unlisten( "*" )` unsubscribes only from the channel named `*`. Use `execute( "UNLISTEN *" )` to unsubscribe from every channel.

taoPQ accepts **1 to 63 UTF-8 bytes** before SQL quoting, with no embedded NUL. A single character can occupy several bytes.
`listen()`, `unlisten()`, `notify()` and `set_notification_handler(channel, handler)` throw `std::invalid_argument` for invalid names before sending SQL or changing a registration.
This also applies when the setter receives an empty handler. For an invalid name, `notification_handler(channel)` returns an empty snapshot and `reset_notification_handler(channel)` does nothing.

Channel names and payloads follow the [`text_type` input rules](Statement.md#text-arguments). Pass strings, views, character arrays or C-string pointers directly.
The methods borrow both arguments for the call. Keep their storage alive and unchanged until the call returns, including during callbacks. Registration stores a copy of the channel name.

A literal such as `"events\0ignored"` is rejected. A mutable character buffer may have unused space after its first NUL. Arrays without a terminator are rejected.
A pointer must refer to a terminated C string. Its array bound is lost, so only the prefix before the first NUL is visible.
A literal `nullptr` fails at compile time. A null pointer variable is invalid text, so channel lookup returns an empty snapshot, reset does nothing and the other methods throw `std::invalid_argument`.

For a type with a user-defined string conversion, pass an explicit `std::string` or `std::string_view`.

The fixed limit matches PostgreSQL's [default identifier limit➚](https://www.postgresql.org/docs/current/sql-syntax-lexical.html#SQL-SYNTAX-IDENTIFIERS). PostgreSQL can truncate longer identifiers, causing a subscription to differ from its local handler name.
taoPQ does not query the server limit. On custom PostgreSQL builds, keep names within both the server's `max_identifier_length` and taoPQ's 63-byte limit.

### Sending Messages

<details class="custom-block details">
<summary><code>c-&gt;notify(channel, payload) → void</code></summary>

```c++
template< text_type C >
void notify( C&& channel );
template< text_type C, text_type P >
void notify( C&& channel, P&& payload );
```

</details>

Use `notify(channel)` or `notify(channel, payload)` to publish an event. Both calls take [text arguments](Statement.md#text-arguments) and return `void`.
Both overloads call `pg_catalog.pg_notify` with the channel and payload as separate query parameters.
taoPQ sends both as text independently of `parameter_traits<std::string_view>`.
Omitting the payload sends an empty string, so `notify( channel )` and `notify( channel, "" )` are equivalent.
Use `""` or `std::string_view{}` for an explicit empty payload. A bare `{}` cannot deduce a text type.
Invalid text inputs such as payloads with embedded NUL throw `std::invalid_argument` before sending SQL.
PostgreSQL checks both parameters for valid UTF-8. An incomplete UTF-8 sequence in the channel or payload raises `tao::pq::character_not_in_repertoire`.

The 63-byte channel limit does not apply to payloads. PostgreSQL enforces its own [payload size limit➚](https://www.postgresql.org/docs/current/sql-notify.html).
With the default server configuration, a UTF-8 payload must be **shorter than 8,000 bytes**.
If the server rejects an oversized payload, `notify()` throws `tao::pq::invalid_parameter_value` (SQLSTATE `22023`).

### Receiving Messages

Call `listen(channel)` to subscribe and `unlisten(channel)` to unsubscribe.
Both calls accept a [text channel name](#channel-names) and return `void`.

PostgreSQL subscriptions belong to a single connection.
Calling `listen(channel)` or `unlisten(channel)` leaves the local handler registration unchanged, even if the command fails.
Use `reset_notification_handler(channel)` to release the registration when you no longer need it.

### Handling Messages

A connection owns one optional global handler and one optional handler per channel.
Both receive the same `const tao::pq::notification&`. Use `n.channel()` to identify the channel and `n.payload()` to read the message.
See the declarations for the [global handler](#global-handler) and [per-channel handlers](#per-channel-handlers).
Both setters accept a function by value or a snapshot of exactly the type returned by either notification getter.
The private alias `notification_callback` denotes the function type shown in the getters.
Passing an empty function, an empty snapshot or a snapshot pointing to an empty function removes the registration.

Both getters return an owning snapshot of the current registration, or an empty `std::shared_ptr` if no handler is registered.
They are `noexcept` and share the callable without copying it. Calling a snapshot and receiving a notification therefore update the same mutable state.
A snapshot keeps the callable alive after replacement, reset, return to a pool or connection destruction.
It does not itself keep the connection alive or extend the lifetime of objects captured by reference.

Pass a snapshot directly to either setter to reinstall the same callable.
Restoring the global handler or replacing an existing channel handler requires no allocation. Adding a channel can allocate.
The channel setter still [validates the name](#channel-names), even for an empty snapshot. If validation, allocation or copying a function fails, the previous registration remains unchanged.

This example wraps the current handler to forward only notifications with a nonempty payload.

```c++
if( const auto previous =
       connection->notification_handler( "events" ) ) {
   connection->set_notification_handler(
      "events",
      [ previous ]( const tao::pq::notification& n ) {
         if( *n.payload() != '\0' ) {
            ( *previous )( n );
         }
      } );
}
```

Direct invocation propagates exceptions to the caller.

### Global handler

<details class="custom-block details">
<summary><code>c-&gt;set_notification_handler(handler) → void</code></summary>

```c++
[[nodiscard]] auto notification_handler() const noexcept
   -> std::shared_ptr<
      const std::function< void( const notification& ) > >;
void set_notification_handler(
   std::function< void( const notification& ) > handler );
void set_notification_handler(
   std::same_as< std::shared_ptr< const notification_callback > >
      auto snapshot ) noexcept;
void reset_notification_handler() noexcept;
```

</details>

Use `set_notification_handler(handler)` to receive notifications on all channels the connection listens to.
Use `notification_handler()` to get a [snapshot](#handling-messages) and `reset_notification_handler()` to remove the registration.

### Per Channel Handlers

<details class="custom-block details">
<summary><code>c-&gt;set_notification_handler(channel, handler) → void</code></summary>

```c++
template< text_type C >
[[nodiscard]] auto notification_handler( C&& channel )
   const noexcept -> std::shared_ptr<
      const std::function< void( const notification& ) > >;
template< text_type C >
void set_notification_handler(
   C&& channel,
   std::function< void( const notification& ) > handler );
template< text_type C >
void set_notification_handler(
   C&& channel,
   std::same_as< std::shared_ptr< const notification_callback > >
      auto snapshot );
template< text_type C >
void reset_notification_handler( C&& channel ) noexcept;
```

</details>

Use `set_notification_handler(channel, handler)` to receive notifications for one [text channel name](#channel-names).
Registering or resetting a handler alone leaves the PostgreSQL subscription unchanged.

Use `notification_handler(channel)` to get a [snapshot](#handling-messages) and `reset_notification_handler(channel)` to remove the registration.

Register the handler first so it is available if the connection delivers notifications during `listen()`.

```c++
connection->set_notification_handler( "events", handler );
connection->listen( "events" );
```

If registration throws, the subscription command never runs.
If `listen()` throws, the handler stays registered. You can retry the subscription or reset the handler.
Keep the channel name alive across both calls, especially if replacing a handler releases its storage.

To stop listening and release the local handler, use

```c++
connection->unlisten( "events" );
connection->reset_notification_handler( "events" );
```

### Notification delivery order

For each notification, taoPQ selects the global and matching channel handler before invoking any callback.
It calls the notification logger first, then the global handler, then the channel handler.
Dispatch keeps the selected handlers alive without copying their callables, so mutable captures retain their state across invocations.

A handler can remove or replace itself or another handler. The getters reflect the change immediately.
The current notification keeps its original selection. The next notification uses the updated registrations, even during the same commit.
This rule also applies to changes made by the notification logger.

This one-shot handler restores the previous channel handler before scheduling a refresh. The next notification goes to the restored handler, if any.
The example uses the notification as a signal and ignores the payload. Keep payloads out of logs unless you have checked what they contain.

```c++
const std::weak_ptr weak{ connection };
const auto previous = connection->notification_handler( "events" );

connection->set_notification_handler(
   "events",
   [ weak, previous ]( const tao::pq::notification& n ) {
      if( const auto c = weak.lock() ) {
         c->set_notification_handler( n.channel(), previous );
         // Schedule a refresh on the event loop.
      }
   } );
```

The notification, channel name and payload are borrowed for the callback. Copy any bytes you need to retain, including data stored in an exception.
Keep objects captured by reference alive for every invocation. Resetting a handler does not cancel an invocation already selected for delivery.
An application that retains a handler snapshot can still invoke it later.

Capturing the connection by shared ownership can create a cycle and prevent its return to a pool. Use a weak pointer as in the example above.
Keep the connection or pool checkout alive [throughout delivery](Callbacks.md#lifetime-during-calls), including the input step of `read_and_dispatch_notifications()`.

### Using a connection during notification delivery

Calling `dispatch_notifications()` or `read_and_dispatch_notifications()` recursively on the same connection throws `std::logic_error` before reading input or removing another notification.
This applies during both automatic and explicit delivery, including the notification logger.

While taoPQ delivers notifications, operations that could interfere with the same connection's database protocol throw `std::logic_error`.
This restriction also covers the input step of `read_and_dispatch_notifications()` and applies through existing transactions and pipelines.

* You cannot execute, prepare, describe or deallocate statements, start or finish transactions, send commands or retrieve results.
* You cannot change result or pipeline modes, request a pipeline flush, synchronize a pipeline, perform COPY transfers or operate on large objects.
* `listen()`, `unlisten()` and `notify()` are commands.
* `quote_identifier()` is also restricted during delivery on the same connection.
* `consume_input()`, `try_flush()` and `is_busy()` are also restricted. Because libpq can process buffered input when checking readiness, `is_busy()` can throw.

You can inspect connection status, change notification handlers and retrieve a saved handler exception.
Use another connection for database work or defer it until delivery returns.
Direct libpq calls through `underlying_raw_ptr()` bypass these checks.

During delivery, do not release the last owner of a separate active transaction, pipeline or COPY object on the same connection.
If its destructor needs to roll back, exit pipeline mode or finish COPY, taoPQ closes the connection to avoid recursive protocol operations.
Delivery stops immediately, skipping any remaining handlers. Explicit delivery reports `tao::pq::connection_error` unless a handler exception is already propagating.
The pool discards a closed connection.

### Asynchronous Notifications

taoPQ delivers notifications automatically while processing database responses, including during commit. If a global or channel handler throws during automatic delivery, taoPQ continues with the remaining handlers and notifications and finishes processing the database response. The connection saves the first exception until you retrieve it. Further failures during this interval are discarded.

`take_notification_exception()` returns the saved exception and clears it, or returns an empty `std::exception_ptr` if no failure is pending. Check it separately from the transaction outcome. A handler failure alone is never a reason to retry a successful commit.

```c++
tr->commit();

// The transaction has already committed.
if( auto failure =
       connection->take_notification_exception() ) {
   std::rethrow_exception( failure );
}
```

The saved exception belongs to the connection. It survives later commands, SQL errors and handler replacement until you take it.
For example, if a handler throws while you read pipeline results, continue processing results and sync markers as usual. A later SQL error still reaches the caller separately.
After you take the saved exception, the next automatic handler failure can be saved again.

For pooled connections, retrieve the exception before returning the connection to the pool. [Returning it](Connection-Pool.md#checkout-settings) clears any pending failure.

```c++
void dispatch_notifications();
void read_and_dispatch_notifications();
```

Both methods invoke callbacks synchronously. Explicit calls to `dispatch_notifications()` and `read_and_dispatch_notifications()` propagate handler exceptions immediately and leave any previously saved exception untouched. If the global handler throws during explicit delivery, the channel handler is skipped for that notification.
The failed notification has already been removed from the queue. Calling either method again resumes with the next available notification using the current handlers.
For example, if a handler replaces itself and then throws, the replacement receives the next matching notification. It never receives a replay of the failed one.
These exception rules also apply when a handler lets a `std::logic_error` from a prohibited operation escape.

### Ownership of saved notification exceptions

```c++
[[nodiscard]] auto take_notification_exception() noexcept
   -> std::exception_ptr;
```

During automatic delivery the connection owns the saved exception through a `std::exception_ptr`.
If that exception owns a `std::shared_ptr` to the connection, the two keep each other alive.
The same cycle can arise indirectly through a transaction that still owns the connection, even if the handler captured only a weak pointer.
Removing the handler leaves the saved exception in place.

Prefer exceptions that own just the diagnostic data they need. For example, copy the payload into a `std::string` instead of storing a pointer or view into the notification.
If the exception needs to refer back to the connection, store a `std::weak_ptr` and check the result of `lock()` before use.

`take_notification_exception()` breaks the cycle by clearing the connection's copy.
If the exception owns the connection, the pool must still wait until all copies of the exception pointer are released and any active exception handling has finished.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
