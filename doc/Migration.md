# Migration guide

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

## 0.10.0 (unreleased)

This guide covers upgrading from **`v1.0.0-beta.3`** (reported as `0.9.0` in the headers and CMake package) to **`0.10.0`**.
If you followed development between releases, also check [intermediate revisions](#intermediate-development-revisions).

> [!WARNING]
> **Rebuild taoPQ and all dependent code with matching headers.** Public layouts have changed, including `connection`, `transaction`, `pipeline`, `parameter`, `result` and `table_writer`.

1. [Check build requirements](#build-changes) and relink your application.
2. [Review code that still compiles](#changes-to-check-even-if-your-code-compiles). Test these paths before deploying.
3. Update affected [statements and sessions](#statement-and-session-changes), [callbacks](#event-loops-and-callbacks), [parameters](#parameters-and-binary-data), [results and COPY](#results-and-copy) and [exception handlers](#exception-handling).

For current usage, see [common tasks](How-To.md) and the [API reference](API.md).
New features include [nonblocking operations](Event-Loop.md), [cancellation](Cancellation.md), [pool limits and reset](Connection-Pool.md), [chrono conversions](Chrono.md) and [structured logging](Logging.md).

## Build changes

- The [minimum supported versions](Requirements.md#compiler-support) are now Xcode 16.4 for Apple Clang and Clang 18 for upstream Clang.
- Build with C++23 or newer and CMake 3.25 or newer. Use libpq 17 or newer at build time and runtime.
- To [run database tests](Development.md#full-suite), rename `TAOPQ_TEST_DATABASE` to `TAOPQ_TEST_CONNECTION_STRING` in your shell and CI configuration. Use a dedicated test database. The old name is ignored.
- Replace `taopq_BUILD_TESTS` with `BUILD_TESTING` in standalone builds. Use `TAOPQ_BUILD_EXAMPLES` to control examples separately. The [release preset](Installation.md#installing-from-source) disables both.
- Link [`taocpp::taopq`](Installation.md#using-the-installed-package) in place of `${taopq_LIBRARIES}`. The target supplies the required language level, libpq and the generated [version header](Headers.md#version-macros). Adding just the source include directory is insufficient.
- taoPQ now always builds a static library, even with `BUILD_SHARED_LIBS=ON`. Rebuild and relink applications when upgrading.
- Update versioned CMake requests to the full `0.10.0` version. Before 1.0, [package matching](Development.md#versioning) requires the same major, minor and patch.

## Changes to check even if your code compiles

| Search your application for | What to verify |
|---|---|
| [Parameter logging](#binary-parameters-and-logging) | Logs can expose text and bytes previously reported as lengths. |
| [Commit after a caught SQL error](#commit-outcomes) | A confirmed rollback now throws. Handle an unknown outcome separately. |
| [Statement names passed as strings](#prepared-statement-names) | Plain strings run as SQL. Use a prepared identifier. |
| [Prepared identifiers in logging callbacks](#layouts-and-prepared-identifiers) | Keep the identifier unchanged until `describe_start()` or `deallocate_start()` returns. |
| [`deallocate()` on a missing name](#deallocating-a-missing-statement) | The call succeeds if the name is valid but absent. |
| [Factory calls with `{}`](#factories-and-borrowed-arguments) | An empty argument can select an expired connection deadline. |
| [Views into `error_message()`](#saving-connection-errors) | Keep the returned string alive. A view into the temporary dangles. |
| [Saved `tr->connection()` references](#retaining-a-connection) | A retained owner can keep a pool checkout occupied. |
| [Dynamic parameter lists](#dynamic-parameter-lists) | Enforce any smaller batch limit yourself. Bind again after changing the original values. |
| [Fixed-size byte arrays](#binary-parameters-and-logging) | Check custom element conversions. `std::array<std::byte, N>` now binds as one `bytea` by default. |
| [Custom parameter conversions](#custom-parameter-traits) | Check which constructor dynamic binding selects and ensure no exception escapes parameter cleanup. |
| [Default-constructed views](#empty-values-and-sql-null) | Empty text and bytes are distinct from SQL NULL. |
| [String parameters](#string-parameters-and-type-inference) | Check inferred types and overloaded SQL functions. |
| [Notification handlers](#notification-delivery) | Check saved failures and register handlers on each checkout. |
| [COPY readers](#migrating-earlier-copy-reader-code) | Reading SQL NULL with `get()` now throws. |
| [Custom result conversions](#custom-result-conversions) | Test NULL handling and overload selection. |
| [Exception handlers](#choosing-handlers) | A catch for `tao::pq::error` misses local logic errors. |

## Statement and session changes

taoPQ now [checks the database and client encodings](Connection.md#checking-the-encoding) when connecting.
If either setting is missing or differs from `UTF8`, connection setup throws `tao::pq::connection_error`.

### Factories and borrowed arguments

`connection::create` and `connection_pool::create` have multiple overloads. Use an explicit function pointer type or a lambda when taking their address.
For a pool factory accepting an lvalue `const std::string_view`, update the former by-value function signature to `const std::string_view&`.
Pass a concrete text type when an old call relied on an implicit conversion or a braced pointer and length.

Lists of keyword and value pairs still work with `connection::create()`, `connection::connect_start()` and `connection_pool::create()`.
For function pointers, replace the initializer-list parameter with `const connection_parameters&` for connections and `connection_parameters` by value for pools.
The [pool factory](Connection-Pool.md#creating-connection-pools) can now move from `std::move( params )`. Pass `params` if you need to reuse the configuration.

**Remove the polling callback argument from both factories.** In particular, change `connection::create( info, {} )` to `connection::create( info )`.
The empty braces now select a [connection deadline](Connection.md#connection-establishment-with-a-deadline) that can already have expired.
For a custom [polling callback](Callbacks.md#customizable-poll-callback), call `connection->set_poll_callback( poll_cb )` after creation or `pool->set_poll_callback( poll_cb )` before checkout.
To manage socket waits during connection establishment, use [`connect_start()`](Connection.md#nonblocking-connection-establishment).

Keep borrowed SQL, `prepared` identifiers, [filenames](Large-Object.md#importing-a-large-object) and [notification arguments](Notifications.md#channel-names) alive and unchanged through the call, including callbacks.
[Prepared statement management](Prepared-Statements.md#operations) copies text names before callbacks run. If the same buffer also supplies borrowed SQL, keep it unchanged for the call.

<a name="prepared-execution-and-retained-owners"></a>

### Prepared statement names

[Prepared names](Prepared-Statements.md#choosing-a-name) now accept any nonempty text, including leading digits, punctuation and whitespace.
If you relied on taoPQ to enforce a naming convention, validate names in your application.
For example, `deallocate( "lookup " )` can succeed while leaving `"lookup"` prepared.

Plain strings passed to `execute()`, `send()` and the COPY constructors always mean SQL.
Existing calls such as `connection->execute( "insert_user", name, age )` still compile and send `insert_user` as SQL.
If session setup already prepared the statement, add `using namespace tao::pq::literals;` and call `connection->execute( "insert_user"_prepared, name, age )`.
For a name held in a variable, pass `tao::pq::prepared( statement_name )`. If you prepare locally, you can pass the identifier returned by [`prepare()`](Prepared-Statements.md#prepared-statements).

### Deallocating a missing statement

In beta.3, `deallocate()` threw `std::runtime_error` for a name missing from the connection's registry.
Now [`deallocate()`](Prepared-Statements.md#deallocating-a-statement) succeeds if a valid name is already absent.
Code that relies on an error for a missing name can explicitly execute SQL [`DEALLOCATE`➚](https://www.postgresql.org/docs/current/sql-deallocate.html).

### Saving connection errors

`connection->error_message()` now returns an owning `std::string`. Replace a saved `const char*` with `const auto message = connection->error_message();`.
Use `message.c_str()` while that string is alive when passing the text to a C API. A pointer or view into a temporary string expires at the end of the expression.
For direct access to libpq's borrowed buffer, use `PQerrorMessage()` with a valid `underlying_raw_ptr()` and copy the text before any further connection operation.

### Retaining a connection

Previously, `const auto& saved = tr->connection();` referred to the transaction's internal pointer.
It now retains a separate owner, even when obtained from a temporary such as `connection->direct()->connection()`.
For a [pooled connection](Connection-Pool.md#ownership-and-return), release that owner when you are ready to return the checkout.

### Transaction and pipeline handles

The public `tao::pq::transaction_base` class and `<tao/pq/transaction_base.hpp>` header have been removed.
Include `<tao/pq/transaction.hpp>`, `<tao/pq/pipeline.hpp>` or the umbrella header `<tao/pq.hpp>`.

On both handles, replace `set_chunk_mode( rows )` with [`set_chunk_mode( { .rows_per_chunk = rows } )`](Transaction.md#streaming-query-results).
Replace `set_single_row_mode()` with `set_chunk_mode( { .rows_per_chunk = 1 } )`.
Check for `result_status::tuples_chunk` instead of `result_status::single_tuple` and keep reading through the final result.
Move [logging callbacks](Logging.md) from `connection.set_single_row_mode` to `connection.set_chunk_mode`. The `before` callback takes an additional `int` for the requested row count.

The other [shared query operations](Transaction.md#shared-operations) keep their usual syntax.

Use `transaction&` or `pipeline&` when a helper accepts only one type.
For a helper that borrowed either through `transaction_base&`, a function template can serve both.
This helper waits for the next pending result on the current transaction or pipeline.

```c++
auto read_one( auto& owner ) -> tao::pq::result
{
   return owner.get_result();
}
```

Make the definition visible to callers or explicitly instantiate it for both types.
To store either kind of owner at runtime, consider a `std::variant` of the two concrete shared pointer types.

- [`shared_from_this()` and `weak_from_this()`](Transaction.md#shared-ownership) preserve the concrete type and constness. Check overload selection even where `auto` still compiles.
- Take member pointers on the concrete class, for example `&tao::pq::transaction::get_result`. Both classes are now non-polymorphic. Replace downcasts from the old base with typed parameters or overloads.

### Transaction options

`transaction()` and `transaction_start()` still use session defaults when called without arguments.
Replace individual enum arguments in either order with one [`transaction_options`](Connection.md#creating-a-database-transaction) aggregate.
When using designated initializers, specify `.isolation` before `.access`. You can omit either field.

```c++
const tao::pq::transaction_options settings{
   .isolation = tao::pq::isolation_level::serializable,
   .access = tao::pq::access_mode::read_only
};
const auto tr = conn->transaction( settings );
```

If you take a pointer to either member function, its signature now takes `transaction_options` by value even when you normally omit the argument.

For [`retry_transaction()`](Transaction.md#options-and-ownership) on a connection or pool, move the former `.isolation` and `.access` fields into `.transaction`.
For example, pass `{ .max_attempts = 5, .transaction = settings }` as the second argument. The retry callback and deadline remain top-level fields.

### Migrating manual pipelines

Keep one [pipeline handle](Pipeline.md#pipeline-ownership) from submission through recovery and completion.
If you have a current transaction or savepoint `tr`, open the pipeline on it. Otherwise open it on the connection `c`.

| Previous call | Replacement |
|---|---|
| `c->enter_pipeline_mode()` | `const auto pl = tr->pipeline();` or `const auto pl = c->pipeline();` |
| `tr->send(...)`, `tr->get_result()` | `pl->send(...)`, `pl->get_result()` |
| `tr->set_single_row_mode()` | `pl->set_chunk_mode( { .rows_per_chunk = 1 } )` |
| `tr->set_chunk_mode( rows )` | `pl->set_chunk_mode( { .rows_per_chunk = rows } )` |
| `c->pipeline_sync()` | `pl->sync()` |
| `tr->consume_pipeline_sync()` | `pl->consume_sync()` |
| `c->exit_pipeline_mode()` | `pl->finish()` |

[Select chunk mode](Pipeline.md#selecting-chunk-mode) separately for each query you want to stream.
Pass `pl` to callbacks that continue the batch. Opening another pipeline throws while the first is active.
Releasing the last owner with unread responses or an unsynchronized group [closes the connection](Pipeline.md#abandonment-and-reuse).
If you opened the pipeline on an explicit transaction, retain `tr` and use it to commit or roll back after `pl->finish()`.

### Migrating derived pools

`connection_pool` is now final. Its optional second factory argument is a `connection_pool_options` object.
Replace `create< my_pool >( info )` with `create( info, options )` and store the resulting shared pointer in your application class.

- Use [connection limits](Connection-Pool.md#connection-limits) to bound capacity, [`initialize`](Connection-Pool.md#initializing-new-connections) to configure new sessions and [`validate`](Connection-Pool.md#custom-validation) to reject connections.
- Keep scheduling and retries in the application. Use [`try_borrow_idle()` and `add_connection()`](Connection-Pool.md#application-managed-creation) to separate checkout from creation.
- The virtual `v_create()` factory is gone. Each pool uses its own connection string. Applications that select different endpoints or credentials can select a pool before checkout.

`shared_from_this()` and `weak_from_this()` now refer to `tao::pq::connection_pool` directly.
Use `connection()` for checkout. The former internal base class and its `get()` method are gone, so all checkout paths apply the pool's configuration and validation.

`connection_pool::attach()` and `connection_pool::detach()` have been removed.
Replace `connection_pool::detach( conn )` with `conn->discard_on_return()` when the goal is to prevent reuse.
If you previously transferred connections between pools, borrow from the destination pool so its connection settings, initialization and limits apply.

### Reading pool counters

Read [pool statistics](Connection-Pool.md#pool-statistics) once with `const auto stats = pool->statistics();` when comparing several counters.

| Previous call | Replacement |
|---|---|
| `pool->size()` | `stats.idle` |
| `pool->empty()` | `stats.idle == 0` |
| `pool->attached()` or `pool->borrowed()` | `stats.borrowed` |

Use `stats.total()` to count all occupied slots, including pending creations and connections being processed.

## Event loops and callbacks

### Callback lifetime and reentrancy

Keep connections, transactions and pipelines alive [throughout each call](Callbacks.md#lifetime-during-calls).
If a callback or parameter conversion can release the last owner, keep a local copy of the shared pointer until the call returns or unwinds.

`is_busy()` and `set_poll_callback()` are no longer `noexcept`. Calling `is_busy()` on the observed connection during a callback or replacing a poller while it runs throws `std::logic_error`.
Defer those calls until the callback returns. See [callback reentrancy](Callbacks.md#callback-reentrancy).

### Custom polling

Change [polling callbacks](Callbacks.md#customizable-poll-callback) on connections and pools from `(int socket, bool wait_for_write, int timeout_ms)` to `(tao::pq::socket_interest interest, std::optional< std::chrono::milliseconds > timeout)`.
Watch `interest.socket` for the events selected by `interest.read` and `interest.write`. Both can be true.
Use `std::nullopt` for an unlimited wait and a zero duration for a nonblocking check.
When forwarding to a native poller that takes integer milliseconds, use `timeout ? static_cast< int >( timeout->count() ) : -1` for intervals supplied by taoPQ.

Passing an empty function to `set_poll_callback()` now restores the built-in poller. In beta.3 the next wait could throw `std::bad_function_call`.
If your application must control all waiting, use the [nonblocking APIs](Event-Loop.md).

### Notification delivery

Replace `listen(channel, handler)` with [registration followed by subscription](Notifications.md#per-channel-handlers).
Channel handlers now receive the same `const tao::pq::notification&` as global handlers. To keep an existing payload callback, adapt it at registration.

```c++
connection->set_notification_handler(
   channel, [ process ]( const tao::pq::notification& n ) {
      process( n.payload() );
   } );
connection->listen( channel );
```

The [native notification accessor](Notifications.md#notification-framework) now returns only `const PGnotify*`.

The following delivery methods invoke callbacks synchronously.

| Previous name | Current name | Input processing |
|---|---|---|
| `handle_notifications()` | `dispatch_notifications()` | Deliver notifications already buffered by libpq without reading the socket. |
| `get_notifications()` | `read_and_dispatch_notifications()` | Read available input first, then deliver buffered notifications. |

`notification_handler()` and `notification_handler(channel)` return shared snapshots. In beta.3 both getters returned function copies.
To [invoke a snapshot](Notifications.md#handling-messages), forward a notification during delivery. For a synthetic payload, call your payload callback directly.

**Automatic notification delivery no longer propagates handler exceptions to the database operation.**
Check [`take_notification_exception()`](Notifications.md#asynchronous-notifications) for the first saved failure. A successful commit still stands if a handler failed.
Explicit delivery through either method above still propagates exceptions immediately.

**Register handlers on each checkout.** [Returning a connection](Connection-Pool.md#ownership-and-return) clears its handlers and saved exceptions.
The default reset policy preserves the server's `LISTEN` subscriptions. A reused session can therefore receive notifications without a matching handler.
Take any saved exception before releasing the checkout. Use a dedicated connection for continuous listening.

### Migrating calls that passed a start time

Remove the argument from `get_result(start)` and `pipeline::consume_sync(start)`. Replace `tr->consume_pipeline_sync(start)` with [`pl->consume_sync()`](#migrating-manual-pipelines).
The old argument supplied the starting point for the relative timeout. It had no effect when the relative timeout was unset.

For a fresh wait budget on each call, keep `set_timeout()` and call the methods without arguments.
To count time from an earlier point across several calls, set an absolute deadline once. For example, on a fresh checkout with a five-second budget starting at `start`, use the following pattern.

```c++
using namespace std::chrono_literals;

const auto start = std::chrono::steady_clock::now();
const auto c = pool->connection( start + 5s );

const auto pl = c->pipeline();
pl->send( "SELECT $1", 42 );
pl->sync();

const auto result = pl->get_result();
pl->consume_sync();
pl->finish();

const auto answer = result.as< int >();
```

For an existing connection, use `c->set_deadline( start + 5s )` if you want to set or replace its limit. The setting persists until changed, reset or returned to the pool.
An absolute deadline also applies to buffered results. Expiry with pending work can close the connection even when a socket is ready.
Manual `send()` and `sync()` leave timing to the caller. Check the budget before submitting work if necessary.

## Parameters and binary data

### Dynamic parameter lists

Replace `tao::pq::parameter<>` and `tao::pq::parameter< Max >` with [`tao::pq::parameter`](Statement.md#dynamic-parameters).
Lists now grow to the PostgreSQL limit of 65,535 positions. If you relied on the default of 16 or a custom limit, enforce it in your code before binding.

**Dynamic lists capture values at binding time.** In beta.3, a bound string could still refer to the caller's storage.
Changing its characters in place could change the next execution. A list now keeps the original value.
To send updated values, call `params.reset( name, age )` before the next execution or pass the values directly to `execute()`.
When [combining a list with ordinary arguments](Statement.md#combining-input-lists), keep any data borrowed by those arguments alive and unchanged through the statement call.

During binding, remove all access to the destination from conversions, range operations and cleanup code.
Do not rely on `std::logic_error` to detect recursive changes.
If a conversion needs the original bindings, copy them before the call. Explicit self-binding such as `params.bind( params )` remains valid.

### Empty values and SQL NULL

A default-constructed `std::string_view` or `tao::pq::binary_view` now sends an empty value. In beta.3 a null `data()` pointer sent SQL NULL.
To send SQL NULL, pass [`tao::pq::null` or a disengaged optional](Parameter-Type-Conversion.md#null).

### String parameters and type inference

In beta.3, `std::string` and `std::string_view` used binary format with an explicit `text` OID for ordinary SQL.
taoPQ now [sends strings as text](Parameter-Type-Conversion.md#string-parameters) and lets PostgreSQL infer the type.
Previously, prepared execution could interpret the original bytes as a binary integer or boolean and silently return the wrong value.
For ordinary SQL, type inference can now change overload resolution or fail when the context leaves the type ambiguous.
Use an explicit cast where needed, for example `SELECT pg_typeof($1::text)` or `SELECT $1::text IS NULL`.

Earlier versions silently truncated a parameter such as `"abc\0def"` to `"abc"`. Passing that literal directly now throws.

### Binary parameters and logging

> [!WARNING]
> Review [parameter logging](Logging.md#logging-query-parameters) before deploying. A logger that prints text and counts binary bytes can now expose the contents of strings, string views, byte vectors and byte spans. Omit or redact sensitive values.

In beta.3, byte vectors and spans used libpq's binary format. An incompatible prepared statement could interpret the bytes as a binary integer or boolean.
The new text representation prevents that interpretation. PostgreSQL still accepts the hexadecimal string for a prepared `text` parameter, and types such as `integer` and `boolean` reject it as invalid input.
Check the [encoded size limit](Parameter-Type-Conversion.md#parameter-lengths).
If you need the binary wire format, use [`binary_parameter`](Binary-Data.md#binary-wire-format) and ensure that each corresponding prepared parameter has type `bytea`.

For `std::array` of `std::byte` or `const std::byte`, [`is_array_parameter<T>`](Parameter-Type-Conversion.md#array-parameter-types) now defaults to `false`.
If you supplied a conversion for individual bytes and need an SQL array, specialize `is_array_parameter<T>` as `true` for the array type or pass `as_array(buffer)`.
Existing scalar conversions for the whole array still take precedence over the built-in `bytea` conversion.

For a temporary owning buffer, keep it in a named variable before taking a view or use `to_binary()` for an independent copy.
For a custom buffer with only `data()` and `size()`, pass those arguments explicitly.
The view overloads no longer promise `noexcept`.

### Arrays and composite parameters

Empty optional composites and arrays of single-column composites can now supply OIDs that earlier versions left unspecified.
Check SQL that relies on type inference or overloaded functions. Use explicit casts where necessary.
Prepared statements retain their declared or inferred parameter types. COPY uses the target column types.
If you take the address of a composite accessor that became static, its address is now a function pointer instead of a pointer to a member function.

If your traits provide both `const &` and `&&` overloads of `element<0>()`, direct arrays and `as_array()` now use the `const &` overload. Check the encoding if the two overloads differ.

Direct array parameters now have the same [encoded size limit](Parameter-Type-Conversion.md#parameter-lengths) as `as_array()`.
Conversion throws `std::length_error` if the complete array text exceeds `INT_MAX` bytes.

### Custom parameter traits

[Dynamic binding](Parameter-Type-Conversion.md#argument-access-during-dynamic-binding) now forwards ordinary arguments just like direct execution.
This includes range elements and arguments passed alongside a parameter list.
If your traits overload on `T&` or `T&&`, check for changes to encoded values, side effects and moves. Use `std::as_const(x)` to select the const overload for a named value.
If you explicitly deleted the rvalue overload, give the temporary a name and bind it as an lvalue.
The `to_taopq()` adapter still calls the conversion with a const lvalue.

Review the destructors of your traits, `to_taopq()` results and implicit conversion temporaries.
taoPQ now requires [nonthrowing parameter cleanup](Parameter-Type-Conversion.md#parameter-cleanup). Move any work that needs to report an error into the conversion itself.

If you defined `parameter_traits<char*>`, move the conversion to a distinct wrapper type.
taoPQ now defines this specialization for mutable C strings.

If you use generated traits directly, construct them in place and pass them by const reference.
Aggregate parameter traits no longer expose the intermediate tuple as `result_t` or derive from its `parameter_traits` specialization.
If you specialized that tuple, check the [aggregate's column count, order and encoding](Parameter-Type-Conversion.md#aggregates). Customize the individual members or replace aggregate parameter registration with a conversion for the whole type.

If you include individual headers and use the built-in tuple conversion, include `<tao/pq/parameter_traits_tuple.hpp>` explicitly.
Call inherited non-static accessors such as `traits.value<0>()` directly. A pointer to a member of the private composite base cannot be applied to the adapter.

The `to_taopq()` adapter still exposes its conversion result as `result_t`. It no longer derives from `parameter_traits<result_t>`. Code that upcasts to that base or uses additional inherited members must change.
Replace static calls such as `adapter_type::length<0>()` with `adapter.length<0>()`. This also applies to `value`, `element` and `copy_to`.
For helpers that read encoded columns, accept the adapter itself by const reference and use the [column operations](Parameter-Type-Conversion.md#taopqparameter_traits-t-).
For reusable SQL bindings, bind the original values to a [`tao::pq::parameter` list](Statement.md#copying-and-combining-lists). You can copy or move the list and destroy the original values after binding.

<a name="trait-and-buffer-changes"></a>

### Constructing parameter traits directly

Direct construction of [integer parameter traits](Parameter-Type-Conversion.md#fundamental-types) now requires the matching integer type.
For example, change `parameter_traits<unsigned>(42)` to `parameter_traits<unsigned>(42u)`.
Previously the constructor formatted the argument in its original type, even when it differed from the specialization.

Direct construction of [string parameter traits](Parameter-Type-Conversion.md#string-parameters) now requires the matching string or view type.
If a custom specialization delegates to `parameter_traits<std::string_view>`, pass an explicit view such as `std::string_view( data, size )` to preserve the full range.
If it delegates to `parameter_traits<std::string>`, pass a string that outlives the borrowing traits.
Ordinary binding still accepts string literals and character pointers.

Direct construction of [optional parameter traits](Parameter-Type-Conversion.md#stdoptional-t-) no longer converts arguments implicitly to `std::optional<T>`.
For example, passing a string lvalue to `parameter_traits<std::optional<std::string>>` could leave the traits borrowing a copy in a temporary optional.
Use `parameter_traits<std::string>` for a plain string. For a nullable string, pass a named `std::optional<std::string>` or `std::nullopt` to the optional traits.

Direct construction of [pair and tuple parameter traits](Parameter-Type-Conversion.md#pair-and-tuple-element-access) now requires the matching pair or tuple type.
Even converting just the integer in a `std::pair<std::string, int>` to `long` could leave the traits borrowing a temporary copy of the string.
For a named pair or tuple `row`, use `parameter_traits<std::decay_t<decltype(row)>>` to preserve the element types.

If a custom specialization passes a byte span to `parameter_traits<binary>`, delegate to `parameter_traits<binary_view>` instead.
The [byte-vector traits](Binary-Data.md#binary-parameters) now take the vector by const reference so they also work with allocators whose vectors cannot convert to a span.
Byte-vector and mutable byte-span traits no longer derive from read-only byte-span traits. Pass the concrete traits by const reference to helpers that previously upcast them.
If you specialized `parameter_traits<std::span<const std::byte, N>>` and relied on mutable spans using it, specialize the mutable span as well or pass a read-only span explicitly.

If a [`to_taopq()` result](Parameter-Type-Conversion.md#taopqparameter_traits-t-) has a nontrivial destructor, the adapter now reports `self_contained == false` unless the result is a `std::string`.
Dynamic binding can incur an extra copy of the encoded values to release the result before the input's memory resource expires.

Constructing `parameter_traits<char*>` or `parameter_traits<const char*>` from a pointer is no longer `noexcept`.
The constructor throws `std::length_error` if the [text length](Parameter-Type-Conversion.md#parameter-lengths) exceeds `INT_MAX` bytes.
Review `noexcept` on custom constructors that delegate to these traits.

Floating-point parameter constructors can throw. [SQL parameter constraints](Parameter-Type-Conversion.md#array-and-copy-serialization) accept SQL-only specializations and check every column accessor.
Check typed COPY separately.

### Large object buffers

Pass the size explicitly when [writing a mutable character array](Large-Object.md#writing-data-to-a-large-object) as a binary buffer.

For custom buffers that provide only `data()` and `size()`, replace `object.write(buffer)` with `object.write(buffer.data(), buffer.size())`.
For contiguous, sized ranges, check the byte count if `std::ranges::size(buffer)` differs from `std::size(buffer)`. To preserve the previous selection, use `object.write(std::data(buffer), std::size(buffer))`.

Pass byte pointers and spans directly. Replace `object.read({ptr, size})` with `object.read(ptr, size)` and `object.read({first, last})` with `object.read(std::span(first, last))`.
Replace `object.write({ptr}, size)` with `object.write(ptr, size)`. If a wrapper relied on implicit conversion to `std::span<std::byte>` or `const std::byte*`, convert it explicitly.

## Results and COPY

### Borrowing from results

Keep a [named result](Result.md#temporary-results-and-borrowing) when borrowing text or obtaining iterators directly from it.
For example, replace `connection->execute( sql ).get( 0, 0 )` with `const auto rows = connection->execute( sql );` followed by `rows.get( 0, 0 )`.
For a single owned value, use `connection->execute( sql ).as< std::string >()`.

Rows, fields and result iterators now [borrow the shared result data](Result.md#copies-moves-and-assignment). Keep a copy of the result to use them after the original is destroyed or reassigned. Swapping two results preserves views into both.

### Reading pairs and tuples

Pass the complete [pair or tuple type](Result.md#pairs-and-tuples) to `as<T>()` on a result, query row or COPY row.

| Before | Now |
|---|---|
| `row.pair<T, U>()` | `row.as<std::pair<T, U>>()` |
| `row.tuple<Ts...>()` | `row.as<std::tuple<Ts...>>()` |

If you use [individual headers](Headers.md#choosing-headers), include `<tao/pq/result_traits_pair.hpp>` or `<tao/pq/result_traits_tuple.hpp>` for the conversion.
In generic code, check element types before forming a pair or tuple. An invalid element such as `void` can cause a compilation error even inside a `requires` expression.

### Reading registered aggregates

Query rows no longer convert implicitly to [registered aggregates](Aggregate-Support.md#reading-an-aggregate).
Replace `const user u = rows[ 0 ];` with `const auto u = rows[ 0 ].as< user >();`.
Pass `row.as< user >()` to functions that expect a `user`.

Replace `for( const user u : rows )` with `for( const auto u : rows.iter< user >() )`.
[Typed iteration](Result.md#typed-iteration) checks the column count even for an empty result.
For a temporary, `connection->execute( sql ).iter< user >()` keeps the result alive for the lifetime of the view.

### Array results

SQL array elements must be [self-contained](Result-Type-Conversion.md#array-result-containers). The parser's element text is temporary even when the result remains alive.
Replace `as< std::list< std::string_view > >()` with `as< std::list< std::string > >()` and update generic code that checks `result_type`.

The built-in array conversion now marks `result_traits<C>::from(text)` as `[[nodiscard]]`.
If you call it only to validate array text, cast the result to `void` to discard it explicitly.

### Custom result conversions

Remove any specializations of [`tao::pq::result_traits_size<T>`](Result-Type-Conversion.md#taopqresult_traits-t-), even if they still compile.
For a custom row conversion that consumes `N` columns, declare `static constexpr std::size_t size = N;` inside `result_traits<T>`.
For generated conversions, use the width taoPQ computes from the components.

For tuples, aggregates and `from_taopq()` conversions, replace `result_traits<T>::from(row, offsets)` with `row.as<T>()` when the columns are in conversion order and the row has the expected width.
For custom column order, [read the columns individually](Result.md#row-data-conversion) with `get<T>()`.

Pair result traits no longer expose `DT` and `DU`. Use `std::remove_cv_t` on the corresponding element type.

Generated [aggregate result conversions](Aggregate-Support.md#requirements) reject bit-fields to prevent silent truncation.
Use ordinary members or register only `is_aggregate_parameter<T>` and supply a checked result conversion.

**SQL NULL in custom results.** A single direct argument now receives its type's `null()` value for SQL NULL, just as a nullable argument in a multi-column conversion does.
Previously the single-argument conversion threw before calling `from_taopq()`.

If `null()` returns a reference or another type convertible to `T`, change its return type to `T` and construct the intended value in `null()`.
Previously, a field and a single-element tuple could select different constructors for the same SQL NULL.

If your specialization overloads `from()` for lvalue and rvalue pointers, taoPQ now selects the lvalue overload consistently.
Previously, SQL array elements and fields whose traits omit `null()` could select the rvalue overload.
If it provides both `from( const Row& )` and `from( Row&& )`, taoPQ now selects the const reference overload consistently. Check the converted values if the overloads differ.

### Decimal and optional fields

[Decimal result conversions](Result-Type-Conversion.md#floating-point-results) reject a leading `+`, NaN payloads, hexadecimal floating-point text and locale-specific decimal separators. Earlier acceptance could depend on the platform.
For [field optionals](Result.md#field-data-conversion), check the widths of both `T` and `std::optional<T>`. Use a row or slice for a multi-column optional.

### Migrating container conversions

The following shortcuts have been removed from both `result` and the blocking [`table_reader`](Bulk-Transfer.md).
Pass the full container type to `as_container()`, including any additional template arguments.
Include the corresponding standard header, such as `<vector>` or `<map>`.
If you use [individual headers](Headers.md#choosing-headers), include `<tao/pq/result_traits_pair.hpp>` for the built-in conversion of map entries.

| Removed call | Replacement |
|---|---|
| `r.vector<T>()` | `r.as_container<std::vector<T>>()` |
| `r.list<T>()` | `r.as_container<std::list<T>>()` |
| `r.set<T>()` | `r.as_container<std::set<T>>()` |
| `r.multiset<T>()` | `r.as_container<std::multiset<T>>()` |
| `r.unordered_set<T>()` | `r.as_container<std::unordered_set<T>>()` |
| `r.unordered_multiset<T>()` | `r.as_container<std::unordered_multiset<T>>()` |
| `r.map<K, V>()` | `r.as_container<std::map<K, V>>()` |
| `r.multimap<K, V>()` | `r.as_container<std::multimap<K, V>>()` |
| `r.unordered_map<K, V>()` | `r.as_container<std::unordered_map<K, V>>()` |
| `r.unordered_multimap<K, V>()` | `r.as_container<std::unordered_multimap<K, V>>()` |

Using the same container preserves its ordering and duplicate handling. For example, `std::multimap` retains every row with the same key, while `std::map` keeps only the first.
Use `as_container<C>()` to collect rows and [`as<C>()`](Result-Type-Conversion.md#array-result-containers) to decode a single PostgreSQL array.

If your custom container provides both operations, [`as_container<C>()`](Result.md#insertion-requirements) now prefers `push_back(value)` over `insert(end(), value)`.
Check that `push_back()` handles the converted value as intended, especially if only `insert()` accepts move-only elements.

### COPY startup

Pass only the transaction and SQL text or prepared identifier to the [`table_reader` and `table_writer` constructors](Bulk-Transfer.md#starting-a-transfer).
Remove any additional arguments, including empty dynamic parameter lists.
For example, replace `table_reader reader( tr, sql, params );` with `table_reader reader( tr, sql );` when `params` is empty.

For [queries that need bound values](Bulk-Transfer.md#copy-and-query-parameters), use a streaming query or populate a temporary table before COPY.
Keep passing row values to `writer.insert()`.

### Synchronous COPY handles

Use a [named reader or writer](Bulk-Transfer.md#transfer-handles-and-input-buffers) for `get_row()`, `parse_row()`, `insert()` and both `insert_raw()` overloads.
These methods require a non-const lvalue. You can still pass temporary values to the writer.

Replace `writer.commit()` with [`writer.finish()`](Bulk-Transfer.md#checking-the-final-response). It still returns the server's row count.
Keep `tr->commit()` for the enclosing database transaction.

Replace `tao::pq::table_writer( tr, sql ).insert( 42 );` with a named writer and finish the transfer explicitly.
Destroying an unfinished synchronous writer attempts to abort COPY.

```c++
tao::pq::table_writer writer( tr, sql );
writer.insert( 42 );
writer.finish();
```

If you used `tao::pq::table_reader( tr, sql ).get_row()` to check for any rows, check the final response too.
An error can arrive after the first row, and destructor cleanup cannot propagate it.

```c++
tao::pq::table_reader reader( tr, sql );
const bool found = reader.get_row();
reader.drain();
```

If you store explicitly typed pointers to the affected member functions, add the `&` qualifier to their types.

### Migrating earlier COPY reader code

**Behavior change for SQL NULL.** Earlier versions returned `nullptr` from `table_row::get(column)` and `table_field::get()` for SQL NULL. Both now throw `tao::pq::conversion_error`.
Replace checks such as `if( const auto* text = row.get( 0 ) )` with an explicit nullable conversion.

```c++
if( const auto text =
       row.optional< std::string_view >( 0 ) ) {
   std::cout << *text << '\n';  // Includes empty text.
}

// For an API that expects a nullable C string.
const char* value = row.optional< const char* >( 0 )
   .value_or( nullptr );
```

The low-level reader methods are part of the supported public API. The following renames have no compatibility aliases.

| Previous name | Current name | Purpose |
|---|---|---|
| `parse_data()` | `parse_row()` | Decode the buffered text row without advancing |
| `has_data()` | `has_row()` | Check whether a parsed row is available |
| `raw_data()` | `row().fields()` | Borrow the current row's decoded field pointers |

Code that used `capacity()` on the former vector should use `reader.columns()` for the expected field count.

### COPY writer waits

The [synchronous COPY writer](Bulk-Transfer.md#writing-rows) now flushes after at most 1 MiB of payload, so even a small insertion can wait.

## Exception handling

### Commit outcomes

If you catch a SQL error and then call `commit()` on the aborted top-level transaction, PostgreSQL can report `ROLLBACK`.
In beta.3, `commit()` returned normally in this case. It now throws [`tao::pq::commit_rolled_back`](Error-Handling.md#taopqcommit_rolled_back).
The transaction has ended without committing. Handle the original error and skip any work that depends on a successful commit.

If you catch a statement error inside a transaction, [roll back the transaction or the failed savepoint](Error-Handling.md#recovery-examples) before continuing.

If taoPQ cannot confirm the outcome after attempting `COMMIT`, catch [`tao::pq::transaction_outcome_unknown`](Error-Handling.md#taopqtransaction_outcome_unknown).
A timeout or connection failure can be the nested cause. Reconcile the write on another connection before retrying.

### Choosing handlers

Storing the [C++ source location](Error-Handling.md#c-source-locations) changes the layout of `tao::pq::error` and its derived exceptions.
Rebuild taoPQ and all dependent code with matching headers.

The [SQLSTATE index](SQLSTATE.md) includes specific exceptions for `10608`, `22P07`, `2203G`, `25P04`, `57P05` and `58P03`. Existing class handlers catch the subclasses.

Catch `tao::pq::error` for libpq failures while escaping a channel identifier or computing a password (formerly `std::invalid_argument`).

The [exception reference](Error-Handling.md) describes the current hierarchy. Review local argument errors, SQL errors and connection failures separately.

Review handlers for [local errors](Error-Handling.md#standard-exceptions). For example, selecting chunk mode without a pending query now throws `std::logic_error`. A nonpositive chunk size throws `std::invalid_argument`.
Handlers for `tao::pq::error` or `std::runtime_error` do not catch these exceptions. Standard exceptions have no `location()`.
Catch `std::invalid_argument`, `std::length_error` and `std::out_of_range` before their base `std::logic_error` if you need to distinguish them.
A missing connection socket now raises `tao::pq::connection_error`, which remains catchable as `tao::pq::error`.

Empty queries, mode changes rejected by libpq, unexpected results and large object operation failures previously threw `std::runtime_error` directly. Existing handlers for `std::runtime_error` still catch them because `tao::pq::error` derives from it.

### Migrating result handlers

Use `result_error` for row and column count mismatches previously reported as `std::runtime_error` or `std::out_of_range`.
Use `conversion_error` for built-in conversions that previously threw `std::invalid_argument`, `std::out_of_range`, `std::overflow_error`, `std::underflow_error` or `std::runtime_error`.
Both types derive indirectly from `std::runtime_error`. Explicit invalid indices and slice bounds still throw `std::out_of_range`.
Exceptions from [user-defined conversions](Result-Type-Conversion.md#conversion-errors) propagate unchanged.

Use [`conversion_error::diagnostics`](Result-Type-Conversion.md#conversion-errors) to locate a failing value without parsing `what()`.
Catch `conversion_error` by `const` reference. Copying it can allocate memory and throw.

### Migrating connection error handlers

A failed [flush or input read](Error-Handling.md#transport-failures) closes the connection. A failed flush formerly threw the less specific `tao::pq::error`.

Previously, `connection_error` also represented SQLSTATE class `08` and supplied a synthetic `08000` for local failures.
It no longer has a `sqlstate` member. Keep `connection_error` for local connection failures and use `connection_exception` for class `08`.
If you previously caught `sql_error` to handle both, add a separate handler for `connection_error`.

```c++
try {
   const auto conn = tao::pq::connection::create( info );
   conn->execute( "SELECT 1" );
}
catch( const tao::pq::connection_error& e ) {
   std::cerr << e.what() << '\n';
}
catch( const tao::pq::sql_error& e ) {
   std::cerr << "SQLSTATE " << e.sqlstate
             << ": " << e.what() << '\n';
}
```

## Intermediate development revisions

Skip this section if you are upgrading directly from beta.3. These changes affect code written against intermediate versions of the development branch.

### Polling named handles

Call [`poll()`](Event-Loop.md#polling-an-attempt) on a non-const lvalue when polling an attempt, COPY handle or task.
The same rule applies to [`query_stream::poll_next()`](Event-Loop.md#streaming-a-query).
For [nonblocking COPY](Nonblocking-COPY.md#operations), call all `try_*()` methods, `parse_row()`, `insert()` and both `insert_raw()` overloads on a non-const lvalue handle.
For example, replace `std::move( writer ).insert( 42 )` with `writer.insert( 42 )`. You can still pass temporary values to the writer.

Replace `c.execute_start( sql ).poll()` with `auto op = c.execute_start( sql );` followed by `auto value = op.poll();`.
Keep the handle for the next poll if the operation is pending.

In a helper taking `T&& op`, call `op.poll()` directly. Both `std::move( op ).poll()` and forwarding an rvalue to `poll()` fail to compile.
You can still pass a temporary to a helper that drives it to completion. Inside a task, you can still [await a temporary attempt or child task](Event-Loop.md#awaiting-operations).
Add the `&` qualifier to explicitly declared pointer-to-member function types for these methods.

### Polling a task with explicit yields

Replace `op.poll_step()` with [`op.poll( tao::pq::stop_on_yield )`](Event-Loop.md#yielding-to-the-event-loop).
The result is still `task_step<T>`. Calls to `op.poll()` continue through yields inline.

Since `poll` is overloaded, `auto fn = &tao::pq::task<int>::poll;` is ambiguous.
To select the original overload, give the pointer an explicit type.

```c++
using operation = tao::pq::task< int >;
using poll_function = std::optional< int > ( operation::* )() &;
poll_function fn = &operation::poll;
```

### Tasks and transaction retries

If a [`retry_transaction()` work callable](Transaction.md#callable-and-result-lifetime) returns `tao::pq::task<T>`, the call now fails to compile on both connections and pools.
Finish the work synchronously and return its result, or [manage retries in the coroutine](Transaction.md#application-managed-retries).
Check [callbacks with a `void` signature](Callbacks.md#callbacks-and-coroutines) separately. They can still discard a returned task silently.

### Nonblocking COPY completion

Replace `writer.try_commit()` with [`writer.try_finish()`](Nonblocking-COPY.md#writing-without-waiting).
Replace `co_await writer.commit()` or `co_await writer.co_commit()` with [`co_await writer.co_finish()`](Nonblocking-COPY.md#copy-await-expressions).
Both complete COPY and leave an explicit transaction open.

### Coroutine operation names

Add the `co_` prefix to these methods and keep the `co_await` at each call site.
For example, replace `co_await writer.ready()` with `co_await writer.co_ready()`.

- [Query stream](Event-Loop.md#awaiting-stream-results) — `next()`
- [Nonblocking COPY reader](Nonblocking-COPY.md#copy-await-expressions) — `ready()`, `get_row()`, `get_raw_data()` and `drain()`
- [Nonblocking COPY writer](Nonblocking-COPY.md#copy-await-expressions) — `ready()` and `abort()`

Keep the `*_start()`, `insert()` and `insert_raw()` names.

### Coroutine return conversions

In a `task<T>`, [`co_return expr;`](Event-Loop.md#returning-values) now passes `expr` to a by-value parameter of type `T`.
Earlier revisions constructed the stored result directly from `expr`. Check constructor selection even if the code still compiles.

- If `T` has both `T(long)` and `explicit T(int)`, `co_return 1;` now selects `T(long)`. Write `co_return T( 1 );` to keep using `T(int)`.
- If `T` has an explicit move constructor, `co_return x;` for a local `T x` can now copy or fail to compile. Use `co_return T( std::move( x ) );` to move explicitly.
- In a `task<std::string>`, replace `co_return view;` with `co_return std::string( view );` for a `std::string_view`.
- If you returned an optional from a `task<bool>`, use `co_return value.has_value();` to preserve the previous presence check. An engaged optional containing `false` returned `true`.

Returning a local or converting to `T` can introduce an extra move into result storage.
If that move can throw, check [exception handling](Event-Loop.md#exceptions-and-recovery) around `co_return` as well as in the caller.

### Coroutine result ownership

Tasks now accept [borrowed values](Event-Loop.md#returning-borrowed-values), including rows, fields and containers of views.
Check that the storage outlives every use by the caller. If the task holds the last copy of a query result, return an owning value such as `std::string` or return the whole result with `task<result>`.
If the task owns the COPY reader, [copy the data you need](Bulk-Transfer.md#keeping-data-across-reads) before returning.

### Coroutine alignment

For over-aligned types `T`, replace `task<T>` with `task<std::unique_ptr<T>>` and construct the result with `std::make_unique<T>( ... )`.
Check by-value parameters, locals and temporaries against the [coroutine alignment limit](Event-Loop.md#type-and-alignment-requirements) even if the task still compiles.

### Placeholder ranges

Replace `placeholders( count, first )` with [`placeholders( { .first = first, .count = count } )`](Statement.md#generating-placeholders).
The single-argument call `placeholders( count )` still starts at `$1`.

### Encoded arrays

The return type of [`as_array()`](Parameter-Type-Conversion.md#explicit-array-conversion) is now unspecified.
Replace `tao::pq::array_parameter<Type>` with `auto` when storing a result.
For a type alias or an optional, use `decltype( tao::pq::as_array( range ) )` with the range you intend to encode.

### Scalar conversions

Some development revisions allowed applications to replace integer parameter and result conversions, floating-point parameter conversions and text parameter conversions.
If your specialization now causes a redefinition error, check the [reserved scalar conversions](Headers.md#reserved-scalar-conversions) and move the conversion to a distinct wrapper type.

### Layouts and prepared identifiers

During development, the underlying type of [`session_reset`](Connection-Pool.md#resetting-sessions-on-checkout) and [`copy_read_status`](Nonblocking-COPY.md#reading-without-waiting) changed from `int` to `std::uint8_t`.

The `_prepared` literal now returns [`tao::pq::prepared_literal`](Statement.md#prepared-statements). Its `name()` returns a `std::string_view`. Conversion to `tao::pq::prepared` is explicit.
If you need the owning type, use `tao::pq::prepared id( "insert_user"_prepared );`. Pass `id` to functions that require `const tao::pq::prepared&`.
Empty literals and literals containing a NUL now fail to compile. Use the `prepared` text constructor for runtime validation.

Calling `std::move(id).name()` consumes the name. Use `id.name()` to borrow it instead.

Earlier development versions copied the name from a `prepared` identifier in [`describe_start()` and `deallocate_start()`](Prepared-Statements.md#nonblocking-prepared-statement-management).
These calls now borrow the identifier. If a callback moves from, replaces or destroys it, defer that change until the start method returns. You can still make the change before polling.
Passing a plain text name still copies it before callbacks run.

`describe()`, `deallocate()`, `describe_start()` and `deallocate_start()` now each take a single [`statement_type`](Statement.md#statement-types) argument.
They no longer accept implicit conversions to `prepared` or `prepared_literal`. Pass the identifier directly, unwrap a `std::reference_wrapper` with `.get()` or convert a custom wrapper explicitly.

If you stored a member function pointer taking `prepared_literal` by value, use a lambda or select a reference specialization such as `&tao::pq::connection::describe< const tao::pq::prepared_literal& >`.
Member function pointers taking `const prepared&` still work.

### Idle pool checkout

Replace `pool->try_borrow()` with [`pool->try_borrow_idle()`](Connection-Pool.md#application-managed-creation).
Only the name changed. The method still returns an empty pointer when no suitable connection is idle.

### Pool initializer settings

Earlier development versions restored the pool's timeout, polling callback and connection logger after initialization.
The [current checkout](Connection-Pool.md#borrowing-connections) keeps changes made by the initializer, including mutable polling callback state.
If an override should apply only during initialization, save the original setting by value and restore it before returning.
Check the lifetime of callback captures. A borrower can outlive the initializer and the pool.
The [checkout deadline](Connection-Pool.md#checkout-with-a-deadline) remains independent of these settings.
If a validator inspects the relative timeout on return, expect it to be cleared before validation.

### Logging callbacks

Paired operations have two independent callbacks, `.before` and `.result`. If you previously assigned a callback directly to an operation, change `log->connection.flush = handler` to `log->connection.flush.before = handler`. Assign standalone callbacks directly.

Update the [wait and poll logging callbacks](Logging.md#waiting-for-results) to receive `socket_interest` after the connection.
`wait` keeps its time point and `poll.result` keeps its status. `poll.before` receives an optional duration. taoPQ recalculates the remaining time before calling the [poller](#custom-polling).

If a callback installs, replaces or resets a [connection logger](Logging.md#logging), defer that change until the enclosing call returns or unwinds.
You can still change the pool logger from a callback.

Earlier development versions skipped recursive calls to the same logging callback on the same object and thread.
Check [logging callbacks](Logging.md#logging) for operations that can trigger them again. For example, an unconditional checkout from the same pool inside `borrow` can exhaust connections or overflow the stack.

Logging handlers now receive `send_close_prepared` instead of `send_query` for `deallocate()`.

### Nonblocking attempts and manual I/O

Replace attempt-level `socket()` and `wait_for_write()` with `interest()`. For connection and cancellation attempts, move the first `poll()` ahead of the first wait.
For manual I/O, use `socket()`, `try_flush()` and `consume_input()` on the connection and `try_get_result()` on the transaction or pipeline.
Replace `connection::send_flush_request()` with [`pipeline::send_flush_request()`](Pipeline.md#pipeline-flush-requests) to request buffered responses from the server.

If a callback moves, replaces or destroys a pool checkout, transaction or prepared statement attempt during `poll()`, defer that action until the call returns.
Earlier development versions kept the operation alive independently of its handle. Follow the [attempt lifetime rules](Event-Loop.md#attempt-lifetime) and rebuild code that stores these handles.

`try_flush()` replaces `flush()` and reverses its return value. Change `watch_write = c->flush();` to `watch_write = !c->try_flush();`. Renaming alone reverses when the event loop watches for writes.

Earlier manual I/O could leave the native handle attached after a transport failure. Now [failed flushes and input reads](#migrating-connection-error-handlers) close the connection.

Recursive `try_flush()` calls on the observed connection now throw `std::logic_error`. Earlier development versions also retained connections, transactions and pipelines across callbacks.
Follow the [callback lifetime and reentrancy rules](#callback-lifetime-and-reentrancy).

### Parameter lists and arrays

Earlier development versions captured ordinary arguments passed alongside a list, even an empty one.
Statement submission now borrows `std::string` and `binary_parameter` data in these calls. Passing `std::move(text)` to `execute()` leaves a top-level `std::string` intact.
If a later conversion or callback reuses the buffer, [bind the value into a list](Statement.md#copying-and-combining-lists) first.

If you used development versions that allowed callbacks to replace input lists, defer changes until the binding or statement call returns.
Alternatively, pass a separate [copy of the list](Statement.md#copying-and-combining-lists) and keep that copy unchanged throughout the call.

Replace `params.capacity()` with [`tao::pq::parameter::max_size()`](Statement.md#inspecting-a-parameter-list) for the PostgreSQL limit. Use `params.size()` for the number of bound positions.

If you relied on constant-time, nonthrowing copies of `parameter<>`, review exception specifications and copies in loops.
Copying a list or calling `reset(other)` copies the parameter arrays and can allocate. Pass a const reference to borrow a list, or move it to transfer ownership.

[Array delimiters](Parameter-Type-Conversion.md#array-delimiters) can no longer be `N`, `U` or `L`. These letters can split a SQL NULL into multiple elements.
If a PostgreSQL type uses one of these delimiters, use a custom conversion for the entire array or select individual elements.

### Typed iteration and result traits

The concrete result iterator types and the return type of `rows.iter<T>()` for lvalue results have changed.
Use `result::const_iterator`, `result::const_reverse_iterator` or `auto` for result iterators.
For a [borrowing typed view](Result.md#typed-iteration) such as `const auto view = rows.iter< int >();`, `view.base()` now returns a `std::ranges::subrange` of result iterators.
`view.base().base()` no longer compiles. Use `rows` directly to access the result.
Keep `view` alive and unchanged for [its typed iterators](Result.md#keeping-iterators-valid).

> [!WARNING]
> Reassigning `rows` leaves both `view` and any saved `view.base()` dangling if it releases the last owner of the original data.
> To keep using either range, [retain the original data](Result.md#copies-moves-and-assignment) with `const auto saved = rows;` before reassignment.
> To read the replacement, create a new view.

For query results and blocking COPY readers, replace `iter<T, U, ...>()` with [`iter<std::tuple<T, U, ...>>()`](Result.md#typed-iteration).
If you forward a parameter pack, preserve the single-type case. `iter<T>()` yields `T` and `iter<std::tuple<T>>()` yields a one-element tuple.

If you used implicit aggregate conversion from a COPY row, use `reader.row().as< user >()` for the current row or `reader.iter< user >()` for [blocking COPY iteration](Bulk-Transfer.md#typed-copy-iteration).

Remove specializations of [`result_traits_self_contained<T>`](Result-Type-Conversion.md#ownership-of-custom-conversions), even if they still compile.
Move each override to a public `static constexpr bool` alongside the conversion, preserving its value.

* For `T::from_taopq()`, use `T::taopq_self_contained`.
* For `bind<T>::from_taopq()`, use `bind<T>::self_contained`.
* For a custom `result_traits<T>`, use `result_traits<T>::self_contained`.

Remove overrides for built-in conversions. Wrappers and registered aggregates inherit ownership from their components.

When a custom conversion returns a reference, [`rows.iter<T>()`](Result.md#typed-iteration) now preserves it on dereference.
A mutable reference now lets you modify the original object, and moving from an rvalue reference can consume it.
Earlier revisions copied or moved the referenced object. If you relied on a copy, use `for( auto item : rows.iter< const widget& >() )` for a copyable `widget`. The view does not cache the conversion or extend the object's lifetime.

If you use `requires` on [`as_container<C>()`](Result.md#container-support) or `result_type<C>` for [SQL arrays](Result-Type-Conversion.md#array-result-containers) to select a fallback, check the container's element requirements separately.
With immovable elements or move-only map keys, these probes can now succeed even when the insertion code fails to compile.

If you specialize `result_traits<std::optional<std::string>>`, array decoding now calls your conversion for non-null elements too.
Single-element tuple result traits no longer expose `DT`. Use `std::remove_cv_t` on the element type.

Rebuild code using `conversion_error` because the [diagnostics member](#migrating-result-handlers) changed its layout.

### Exception handlers in development builds

When `retry_transaction()` failed and its rollback also failed, only the rollback exception reached the caller.
Catch [`tao::pq::rollback_failed`](Error-Handling.md#taopqrollback_failed) on both connections and pools. Inspect `original_exception` for the first failure and `rollback_exception` for the error you previously caught directly, such as `timeout_reached`.

If you caught `tao::pq::error` for pending results, unavailable chunk mode or invalid chunk sizes, [update the handlers for local errors](#choosing-handlers).
Catch `tao::pq::error` instead of `std::overflow_error` for savepoint identifier exhaustion.

### COPY handles

The [COPY startup change](#copy-startup) also applies to `table_reader::start(tr, statement)` and `table_writer::start(tr, statement)`.

The layouts of `table_reader`, `nonblocking_table_reader` and `nonblocking_table_writer` changed with exclusive ownership of nonblocking COPY state.
Rebuild the library and applications together. Check callbacks against the [handle lifetime requirements](Nonblocking-COPY.md#copy-ownership-and-recovery).

On both readers, replace `reader.fields()` with [`reader.row().fields()`](Bulk-Transfer.md#accessing-copy-fields-directly). This also works on const readers.
Use `reader.has_row()` to check availability. The old accessor returned an empty span when no row was available. Now `row()` throws `std::logic_error` in that case.

After completion, [`nonblocking_table_reader::parse_row()`](Nonblocking-COPY.md#reading-without-waiting) now returns `false` instead of throwing `std::logic_error`.
Use the [read or drain result](Bulk-Transfer.md#recognizing-reader-completion) to detect completion. A pending read also leaves no buffered row.

Earlier development versions rejected recursive reader operations during standalone COPY row and field conversions with `std::logic_error`.
Keep the reader [alive and unchanged during conversion](Bulk-Transfer.md#reader-callbacks). Defer advancing, cancelling or draining it until the conversion returns or unwinds.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
