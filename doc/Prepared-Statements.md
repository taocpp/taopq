# Prepared Statements

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A prepared statement belongs to one session. Keep the same [pool checkout](Connection-Pool.md#borrowing-connections) for preparation and execution or [prepare it on every session](Connection-Pool.md#initializing-new-connections).

On an idle connection with the name `greet` available, prepare once and pass the returned identifier to `execute()`.
The two results contain `Hello, Ada` and `Hello, Grace`. See [operations](#operations) for all three calls and their nonblocking equivalents.

```c++
const auto greet = connection->prepare(
   "greet", "SELECT 'Hello, ' || $1" );

const auto first = connection->execute( greet, "Ada" );
const auto second = connection->execute( greet, "Grace" );
connection->deallocate( greet );
```

## Executing by name

Both `"find_user"_prepared` and the identifier returned by `prepare( "find_user", sql )` select [prepared execution](Statement.md#prepared-statements) by name.
A plain string passed to `execute()` or `send()` means SQL.

```c++
using namespace tao::pq::literals;

// Session setup prepared find_user with one parameter.
connection->execute( "find_user"_prepared, 42 );
```

## Operations

In the reference, `call → result` shows a common call and its return type. Expand a summary for the exact declarations. Here `c` is a connection handle.

[Choose a name](#choosing-a-name) · [Prepare and deallocate](#preparing-and-deallocating) · [Describe](#describing-prepared-statements) · [Use an event loop](#nonblocking-prepared-statement-management)

| Synchronous call | Nonblocking start | Completed `poll()` |
|---|---|---|
| [`prepare(name, sql) → prepared`](#preparing-a-statement) | [`prepare_start(name, sql) → prepare_attempt`](#nonblocking-prepared-statement-management) | Engaged `std::optional<prepared>` |
| [`describe(id) → result`](#describing-prepared-statements) | [`describe_start(id) → describe_attempt`](#nonblocking-prepared-statement-management) | Engaged `std::optional<result>` |
| [`deallocate(id) → void`](#deallocating-a-statement) | [`deallocate_start(id) → deallocate_attempt`](#nonblocking-prepared-statement-management) | `true` |

`name` and `sql` each accept a [text argument](Statement.md#text-arguments). `id` accepts a text name, a `prepared` or a `prepared_literal`.
With a literal such as `"find_user"_prepared`, `describe()`, `deallocate()` and their nonblocking counterparts use the literal directly. They perform no runtime validation, copying or allocation for the name.
The synchronous calls wait for a complete response. See [interrupted operations](Connection.md#interrupted-synchronous-operations) and [pending attempts](#nonblocking-prepared-statement-management).

Finish pending commands and leave pipeline mode before preparing, describing or deallocating a statement.
With pending results or in pipeline mode, these calls throw `std::logic_error` without sending a command or reading queued results.
A closed connection or failed send raises `tao::pq::connection_error`. Server errors follow the [SQL error rules](Error-Handling.md#sql-errors).

## Choosing a name

Names are case-sensitive. Start with an ASCII letter or underscore, then use only ASCII letters, digits and underscores.
Preparing an existing name again, even with the same SQL, raises `tao::pq::duplicate_prepared_statement` (SQLSTATE `42P05`).
Reuse the identifier or deallocate the old statement before preparing a replacement.

The [`_prepared` literal](Statement.md#prepared-statements) checks these rules at compile time. The `prepared` constructor, `prepare()`, `describe()` and `deallocate()` check text arguments at runtime before sending any command.
For example, `deallocate( "lookup\0suffix" )` throws `std::invalid_argument` and leaves `lookup` available.
As with other [text arguments](Statement.md#text-arguments), a raw pointer supplies only the text up to its first NUL.

## Preparing and deallocating

### Preparing a statement

<details class="custom-block details">
<summary><code>c-&gt;prepare(name, sql) → prepared</code></summary>

```c++
template< text_type N, text_type T >
auto prepare( N&& name, T&& statement ) -> prepared;
```

</details>

Use `connection->prepare(name, sql)` to [register a statement](https://www.postgresql.org/docs/current/sql-prepare.html) on this session.

Pass the name and SQL text. On success, `prepare()` returns an owning [prepared statement identifier](Statement.md#prepared-statements).
Both `prepare()` and `prepare_start()` borrow SQL for the call, copying a [string view](Statement.md#string-views) for NUL termination.
Both copy the name even when passed an rvalue `std::string`. This keeps the SQL valid if it uses the same string or a pointer into it.
The [standalone identifier constructor](Statement.md#prepared-statements) can still move from an rvalue string.
Discarding the returned identifier leaves the statement prepared. For a name known only at runtime, use `tao::pq::prepared( name )`.

### Deallocating a statement

<details class="custom-block details">
<summary><code>c-&gt;deallocate(id) → void</code></summary>

```c++
template< text_type T >
void deallocate( T&& name );
void deallocate( const prepared& id );
void deallocate( const prepared_literal id );
```

</details>

Use `connection->deallocate(id)` to release a prepared statement before the session ends. It returns `void`.
Both `deallocate(id)` and [`describe(id)`](#describing-prepared-statements) accept a [text name](Statement.md#text-arguments), a `const prepared&` or a `prepared_literal` by value.

For a `std::string_view`, `prepare()`, `describe()` and `deallocate()` use exactly the supplied range.
For example, `deallocate( std::string_view( "lookup_suffix", 6 ) )` closes `lookup`.
An embedded NUL within the range is invalid. Types that only convert implicitly to a view must supply the view explicitly.

`describe()` and `deallocate()` borrow a `prepared` identifier for the call. Keep it alive and unchanged, including during logging callbacks.
When given text instead, both functions validate and copy the name. No overload consumes its argument, even when passed an rvalue.
Passing a moved-from identifier with an empty name throws `std::invalid_argument`.
As with `prepare()`, copying a text name can throw an allocation exception before the pipeline mode check.

All overloads of `deallocate()` send a PostgreSQL [Close message➚](https://www.postgresql.org/docs/current/protocol-flow.html#PROTOCOL-FLOW-EXT-QUERY) using `PQsendClosePrepared` and wait for completion.
Closing a valid name that is already absent succeeds, even inside a transaction.
You can safely repeat the call as long as the name has not been reused. If it has, the same identifier closes the newly prepared statement.
Executing a missing statement still throws `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`).

## Describing Prepared Statements

<details class="custom-block details">
<summary><code>c-&gt;describe(id) → result</code></summary>

```c++
template< text_type T >
[[nodiscard]] auto describe( T&& name ) -> result;
[[nodiscard]] auto describe( const prepared& id ) -> result;
[[nodiscard]] auto describe( const prepared_literal id )
   -> result;
```

</details>

Call `describe()` on the connection that owns the statement to inspect its input types and output columns without executing it.
Pass a prepared identifier or the exact statement name. As with [`deallocate()`](#preparing-and-deallocating), taoPQ borrows an identifier and copies a text name.
This example releases the statement before inspecting the description to show that the result owns its metadata.

```c++
const auto id = connection->prepare(
   "labelled_id",
   "SELECT $1::integer AS id, $2 AS label" );
const auto description = connection->describe( id );
connection->deallocate( id );

using tao::pq::oid;
assert( description.parameters() == 2 );
assert( description.parameter_type( 0 ) == oid::int4 );  // $1
assert( description.parameter_type( 1 ) == oid::text );  // $2

assert( description.columns() == 2 );
assert( description.name( 1 ) == "label" );
assert( description.type( 1 ) == oid::text );
```

The returned [result](Result.md#prepared-statement-parameters) owns a snapshot of the description. It has no rows, even for a query that would return data.
An `INSERT`, `UPDATE` or `DELETE` without `RETURNING` has zero output columns.
After deallocation, reuse of the name, pool return or connection destruction, the snapshot remains valid.

Each call sends one [Describe request](https://www.postgresql.org/docs/17/libpq-async.html) using `PQsendDescribePrepared` and waits for its response with the usual [timeout](Connection.md#timeouts) and polling callback.
taoPQ does not cache descriptions or issue implicit requests during preparation or execution.
Finish any pending command before calling `describe()`. A missing statement raises `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`).
As with other server errors, this can leave an explicit transaction in need of rollback.

## Nonblocking Prepared Statement Management

For an [event loop](Event-Loop.md#event-loop), start an operation on the connection and drive the returned move-only attempt.
The arguments follow the same text and identifier rules as the synchronous methods above.
Each attempt follows the [common polling protocol](Event-Loop.md#polling-an-attempt) and [readiness rules](Event-Loop.md#readiness-and-event-triggering). Include `<tao/pq.hpp>` for all three types.

<details class="custom-block details">
<summary><code>c-&gt;prepare_start(name, sql) → prepare_attempt</code></summary>

```c++
template< text_type N, text_type T >
[[nodiscard]] auto prepare_start( N&& name, T&& statement )
   -> prepare_attempt;

// prepare_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() -> std::optional< prepared >;
```

</details>

<details class="custom-block details">
<summary><code>c-&gt;describe_start(id) → describe_attempt</code></summary>

```c++
template< text_type T >
[[nodiscard]] auto describe_start( T&& name ) -> describe_attempt;
[[nodiscard]] auto describe_start( const prepared& id )
   -> describe_attempt;
[[nodiscard]] auto describe_start( const prepared_literal id )
   -> describe_attempt;

// describe_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() -> std::optional< result >;
```

</details>

<details class="custom-block details">
<summary><code>c-&gt;deallocate_start(id) → deallocate_attempt</code></summary>

```c++
template< text_type T >
[[nodiscard]] auto deallocate_start( T&& name )
   -> deallocate_attempt;
[[nodiscard]] auto deallocate_start( const prepared& id )
   -> deallocate_attempt;
[[nodiscard]] auto deallocate_start( const prepared_literal id )
   -> deallocate_attempt;

// deallocate_attempt
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() -> bool;
```

</details>

<details class="custom-block details">
<summary>Copy, move and destruction of prepared statement attempts</summary>

```c++
// prepare_attempt
prepare_attempt( const prepare_attempt& ) = delete;
prepare_attempt( prepare_attempt&& ) noexcept;
auto operator=( const prepare_attempt& )
   -> prepare_attempt& = delete;
auto operator=( prepare_attempt&& ) noexcept -> prepare_attempt&;
~prepare_attempt();
```

```c++
// describe_attempt
describe_attempt( const describe_attempt& ) = delete;
describe_attempt( describe_attempt&& ) noexcept;
auto operator=( const describe_attempt& )
   -> describe_attempt& = delete;
auto operator=( describe_attempt&& ) noexcept
   -> describe_attempt&;
~describe_attempt();
```

```c++
// deallocate_attempt
deallocate_attempt( const deallocate_attempt& ) = delete;
deallocate_attempt( deallocate_attempt&& ) noexcept;
auto operator=( const deallocate_attempt& )
   -> deallocate_attempt& = delete;
auto operator=( deallocate_attempt&& ) noexcept
   -> deallocate_attempt&;
~deallocate_attempt();
```

</details>

Call `poll()` immediately. For `prepare_start()` and `describe_start()`, an empty optional means pending. For `deallocate_start()`, `false` means pending.
Use `interest()` to watch for reading and, when requested, writing. Poll again on either event.
The attempt flushes output and consumes input internally. It needs the complete response before returning the identifier, description or `true`.

Use the [example helpers](../example/attempt.hpp) to check the deadline before each submission, before each poll and around each socket wait.
`complete()` unwraps the optional returned by a successful preparation or description.

```c++
check_deadline( deadline );
const auto id = complete(
   connection->prepare_start( "echo_id", "SELECT $1 AS id" ),
   deadline );

check_deadline( deadline );
const auto description = complete(
   connection->describe_start( id ), deadline );
description.expect_columns( 1 );

// Execute and read the full response on this session.

check_deadline( deadline );
complete( connection->deallocate_start( id ), deadline );
```

In the [runnable example](../example/event_loop/main.cpp), `main()` passes the identifier for `sum_int` to `check_description()` and `deallocate_after_commit()`.
The query function sends the statement on the same session with `tr.send( "sum_int"_prepared, 19, 23 )`.
The example [handles deallocation separately](../example/event_loop/transaction.hpp) so optional cleanup cannot change the confirmed commit outcome.
The application supplies the deadline. The attempts never wait for socket readiness or use the connection timeout or polling callback.
Logging, notice and notification callbacks still run synchronously.

**Ownership.** `prepare_start()` copies the name for the identifier returned by `poll()`.
`describe_start()` and `deallocate_start()` use literal storage directly. For text and `prepared` arguments, they copy the name before invoking callbacks, even for rvalues.
Neither attempt retains the name after submission.
`prepare_start()` follows the [usual SQL borrowing rules](Statement.md#text-arguments). Keep borrowed SQL unchanged during callbacks, even when it shares storage with the name.
The start method submits the command before returning. You can reuse the original name and SQL buffers immediately afterwards, before the first `poll()`.
The attempt keeps the connection, pool checkout and current transaction or savepoint alive until completion.
Keep your own connection or transaction reference to execute the statement afterwards. The returned identifier owns only its name.
The returned description owns an independent metadata snapshot.

**Exclusive access.** These operations work inside transactions and savepoints. Finish pending results and exit pipeline mode first.
While an attempt is active, other protocol operations on the same connection throw `std::logic_error`. This includes transaction control, manual I/O and explicit notification processing.
You can inspect metadata, change handlers or timeouts, use an existing cancellation handle or call `close()` outside callbacks.
Recursive polling from a callback throws `std::logic_error` and leaves the outer poll in progress. Native libpq access bypasses these checks.

**Attempt lifetime.** You can [move the handle between calls](Event-Loop.md#attempt-lifetime), including after a pending poll.
Callbacks must not move, overwrite or destroy the active handle.

**Completion and failure.** Success and terminal exceptions consume the attempt.
Using a moved-from or consumed attempt throws `std::logic_error`.

* Invalid arguments, pipeline mode and local allocation failures before submission leave existing work untouched. A closed connection raises `connection_error`. Pending query results raise `std::logic_error`. You can still read a pending query through its original owner.
* A fully consumed server error raises the usual [SQLSTATE exception](Error-Handling.md). The connection remains usable, subject to rollback of an aborted transaction. Describing a missing statement fails and deallocating a missing statement succeeds.
* A communication failure, missing result or malformed response closes the connection.
* Destroying or overwriting an unfinished attempt between calls abandons it immediately. Abandonment closes the connection without waiting, even if the server may have completed the command.
* If completion releases the last owner of a database transaction or savepoint, taoPQ closes the connection to avoid a blocking automatic rollback. Keep the transaction alive and [finish it explicitly](Transaction.md#nonblocking-transaction-control).

## Manually Prepared Statements

PostgreSQL tracks prepared statements for the session. taoPQ keeps no registry.
Names created with SQL [`PREPARE`➚](https://www.postgresql.org/docs/current/sql-prepare.html) can be used with the same execution, description and deallocation APIs, subject to the identifier rules above.
Use the exact server-side spelling. PostgreSQL folds unquoted SQL names to lower case.

```c++
using namespace tao::pq::literals;

connection->execute( "PREPARE answer(int) AS SELECT $1 + 1" );
const int value = connection->execute( "answer"_prepared, 41 )
   .as< int >();
connection->deallocate( "answer"_prepared );
```

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
