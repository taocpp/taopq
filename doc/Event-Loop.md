# Event Loop

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

- [Poll an attempt](#polling-an-attempt) to connect, borrow a connection, [run one statement](#running-one-statement), manage transactions or prepared statements, request cancellation or start COPY. The attempt handles socket I/O.
- [Start with coroutines](Coroutines.md), [compose attempts](#composing-attempts-with-coroutines) and [yield to the event loop](#yielding-to-the-event-loop) during longer transfers.
- [Stream a query](#streaming-a-query) with `poll_next()` or [await each result](#awaiting-stream-results) in a task.
- [Drive a query manually](#driving-a-query) for [pipelines](Pipeline.md#choosing-pipeline-mode) or direct control over socket I/O. Use the connection for I/O and the transaction or pipeline to retrieve results.

[Register sockets](#readiness-and-event-triggering) · [Framework integrations](Integrations.md) · [Handle concurrent work](#multiple-concurrent-operations) · [Set deadlines](#notifications-and-deadlines) · [Operation reference](#operation-reference)

Start with the [event_loop example](../example/event_loop/main.cpp). It uses `execute_start()` inside a transaction and shares [one deadline](#notifications-and-deadlines) from connection setup through commit or rollback.
To repeat a transaction, [classify the outcome and schedule another attempt](Transaction.md#application-managed-retries) in the event loop.

## Polling an attempt

Check your [deadline](#notifications-and-deadlines) before calling a [start function](#start-functions). It can submit work immediately.
Keep the returned handle alive until the operation finishes. Both `poll()` and [`poll_next()`](#streaming-a-query) require a non-const lvalue.

1. Call `poll()` **immediately** after starting. A nonempty pointer, an engaged optional or `true` means success.
2. On an incomplete result, call `interest()`. This returns a snapshot by value without advancing the operation or performing network I/O.
3. Register the borrowed socket for the requested events. At least one flag is set. When both are set, **either event** is enough to resume.
4. Remove or disable the registration before polling again. Retrieve a fresh interest after every incomplete step. Both the descriptor and the flags can change. [Recheck readiness](#readiness-and-event-triggering) even when neither changes.

> [!WARNING]
> Polling a temporary such as `answer( c ).poll()` fails to compile. Use `auto op = answer( c );` followed by `auto value = op.poll();`.
> Keep `op` between callbacks if the poll returns pending. Destroying a pending [task](#task-deadlines-and-abandonment) can close the connection.

For example, call `tao::pq::connection::connect_start( info )` once and keep the attempt in your operation state.
See how [Boost.Asio, GLib, libevent, libuv and Qt](Integrations.md) drive the same query.
Use a [one-shot callback](#one-shot-adapter) to repeat these steps, or see the [example helper](#waiting-in-the-examples) for a loop that waits on one socket.

Never close the borrowed socket yourself. Remove registrations before [abandoning an attempt](#attempt-lifetime).
If a commit has already started, [preserve its outcome](#handling-an-in-flight-commit).
After COPY startup, resume the pending read, write or finish step on each readiness event.

## Running one statement

Use `execute_start()` for a single SQL command or prepared statement. On an idle connection it uses autocommit. Inside a transaction or savepoint, call it on the current transaction handle.
The attempt delivers the complete result. To process rows as they arrive, [compare streaming options](Performance.md#retrieval).

```c++
check_deadline( deadline );
auto query = connection->execute_start( "SELECT $1::integer + $2", 19, 23 );
const auto answer = complete( query, deadline ).as< int >();
```

Here [`complete()`](#waiting-in-the-examples) waits on one socket. In an event loop, keep the attempt and [poll it](#polling-an-attempt) from your coroutine or callback as in the [framework examples](Integrations.md).
Check the deadline **before** starting. The call submits once and returns without waiting for the response.

<details class="custom-block details">
<summary><code>connection-&gt;execute_start(statement, args...)</code> or <code>tr-&gt;execute_start(statement, args...) → query_attempt</code></summary>

```c++
// connection and transaction
template< statement_type S, typename... As >
   requires internal::statement_parameters< As... >
[[nodiscard]] auto execute_start( S&& statement, As&&... as ) -> query_attempt;

// query_attempt
query_attempt( const query_attempt& ) = delete;
query_attempt( query_attempt&& ) noexcept;
auto operator=( const query_attempt& ) -> query_attempt& = delete;
auto operator=( query_attempt&& ) noexcept -> query_attempt&;
~query_attempt();

[[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
[[nodiscard]] auto poll() & -> std::optional< result >;
[[nodiscard]] auto interest() const -> socket_interest;
```

</details>

Include `<tao/pq.hpp>`. The [statement and parameter rules](Transaction.md#statement-submission) are the same as for `execute()`. You can reuse the input buffers when `execute_start()` returns.
The move-only `query_attempt` keeps the transaction and connection alive until completion or failure.
Keep your own transaction handle to commit or roll back later. If the attempt releases the last owner of a transaction that needs rollback, [the connection closes](Transaction.md#transaction-destruction).
Starting in pipeline mode, with a pending response or on the wrong transaction throws `std::logic_error`. The attempt reserves the protocol until it finishes.

| Outcome of `poll()` | Next step |
|---|---|
| `std::nullopt` | Register the current `interest()` and resume on either requested event. |
| Engaged optional | Use the owning [result](Result.md), even if it has zero rows. |
| [SQL exception](Error-Handling.md#sql-errors) after a complete response | The protocol is synchronized. Roll back a failed transaction or savepoint before continuing. |

`poll()` flushes output, checks buffered results and reads available input. It never waits for readiness or uses the connection's timeout or polling callback.
Competing protocol calls such as `try_flush()`, `consume_input()` and `try_get_result()` throw `std::logic_error`. A recursive poll throws `std::logic_error` and leaves the outer poll in control.
To request cancellation while the query is pending, use [`query.make_cancel_handle()`](Cancellation.md#cancelling-a-pending-query) between polls. Keep driving the query even if cancellation dispatch fails.

For COPY, use the [nonblocking transfer handles](Nonblocking-COPY.md). An unexpected COPY response closes the connection and throws `tao::pq::error`.

Destroying or overwriting a pending attempt closes the connection without waiting. A [transport failure](Error-Handling.md#transport-failures) also closes it. If the server already reported a SQL error, its diagnostics take precedence.
Losing the response does not tell you whether an autocommit write took effect. See [attempt lifetime](#attempt-lifetime) and [cancellation](Cancellation.md#query-cancellation).

## Composing attempts with coroutines

Use `tao::pq::task<T>` to write a sequence of operations as one pollable attempt.
Include `<tao/pq/task.hpp>` explicitly. The task needs no scheduler or event loop library.
To await a task directly in a Boost.Asio or standalone Asio coroutine, opt into [experimental Asio support](Integrations.md#awaiting-tasks-in-asio).

```c++
#include <string>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

auto answer( tao::pq::connection& c ) -> tao::pq::task< int >
{
   const auto r = co_await c.execute_start(
      "SELECT $1::integer + $2", 19, 23 );
   co_return r.as< int >();
}

auto run( std::string info ) -> tao::pq::task< int >
{
   const auto c = co_await tao::pq::connection::connect_start( info );
   co_return co_await answer( *c );
}
```

To wait synchronously, use the [example helper](#waiting-in-the-examples) from `example/attempt.hpp` in the checkout.
With a connection string `info` and an absolute deadline in libpq microseconds, `complete( run( info ), deadline )` returns `42`.
The helper checks the deadline between polls. A [submission deadline](#task-deadlines-and-abandonment) also needs checks inside the task.

### Polling and completion

In an event loop, keep `auto op = run( info );` and [poll it like any attempt](#polling-an-attempt).
The first poll starts the body. Ordinary `poll()` runs on the calling thread through immediate completions, nested tasks and explicit yields.
When a child needs I/O, read a fresh `op.interest()` for the innermost child.
To [stop at each yield](#yielding-to-the-event-loop), use `op.poll( tao::pq::stop_on_yield )`.

| Task | Pending | Successful `poll()` |
|---|---|---|
| `task<T>` | `std::nullopt` | Engaged `std::optional<T>` |
| `task<void>` | `false` | `true` |

For example, a completed `task<bool>` can return an engaged optional containing `false`.
For `task<std::optional<int>>`, only the outer optional reports completion.

<details class="custom-block details">
<summary>Task declarations</summary>

```c++
template< internal::task_result T >
class [[nodiscard]] task final
{
public:
   task( const task& ) = delete;
   auto operator=( const task& ) -> task& = delete;
   task( task&& ) noexcept;
   auto operator=( task&& ) noexcept -> task&;
   ~task();

   [[nodiscard]] auto poll() & -> internal::task_response< T >;
   [[nodiscard]] auto poll( stop_on_yield_t ) & -> task_step< T >;
   [[nodiscard]] auto interest() const -> socket_interest;
};
```

</details>

Follow the [attempt lifetime rules](#attempt-lifetime). Move a task only between calls.
The same lifetime and failure rules apply to `poll()` and [`poll( stop_on_yield )`](#yielding-to-the-event-loop).
Recursive polling throws `std::logic_error` and leaves the outer poll in control.
Call `interest()` only while waiting for I/O. Otherwise it throws `std::logic_error`, including after a yield.
An exception from the child's `interest()` leaves the task pending.

### Awaiting operations

Within a task, `co_await` takes ownership of a temporary or a non-const rvalue attempt, task or borrowed operation.
Methods with the `co_` prefix create operations exclusively for `co_await`. They borrow the stream or COPY handle and perform no I/O until awaited.

A task starts lazily, but its arguments are evaluated immediately.
Passing `c.execute_start( ... )` by value to a coroutine can submit SQL before the first poll. Destroying the unpolled task then abandons the pending query and closes the connection.

Use `co_await std::move( op )` for a named attempt or task. The await expression immediately polls it.
If the previous poll requested I/O, [wait for readiness](#polling-an-attempt) and remove any socket registration before awaiting it.
A task suspended at [`yield()`](#yielding-to-the-event-loop) can resume immediately.

| [Operation](#start-functions) or task | Value of `co_await` |
|---|---|
| `connect_start`, `connection_start` | `std::shared_ptr<connection>` |
| `transaction_start`, `subtransaction_start` | `std::shared_ptr<transaction>` |
| `execute_start`, `describe_start` | `result` |
| [`stream.co_next()`](#awaiting-stream-results) | One `result`, either a chunk or the terminal response |
| [COPY reader](Nonblocking-COPY.md#copy-await-expressions) | `void` for `co_ready()` and `co_drain()`, `bool` for `co_get_row()`, `std::string_view` for `co_get_raw_data()` |
| [COPY writer](Nonblocking-COPY.md#copy-await-expressions) | `void` for `co_ready()` and `co_abort()`, `std::size_t` for `co_finish()` |
| `prepare_start` | `prepared` |
| `commit_start`, `rollback_start`, `deallocate_start` | `void` |
| `cancel_start` | `void` confirms [dispatch only](Cancellation.md#cancellation-outcomes) |
| `task<T>` | `T`, including `void` |
| [`tao::pq::yield()`](#yielding-to-the-event-loop) | `void` |

Only these operations are supported. Drive concurrent operations separately.
For [graceful cancellation](Cancellation.md#cancelling-an-awaited-query), arrange access to the cancellation handle before transferring the query.

### Task results and lifetime

The coroutine frame holds by-value parameters. Keep borrowed data, including reference arguments, view storage, the object behind `this` and any capturing lambda's closure, alive and valid through their last use.
Even the first use can occur after the coroutine call returns. In the example, `run()` keeps the connection alive while `answer()` borrows it.

#### Returning values

Use `co_return;` for `task<void>`. In a `task<T>`, `co_return expr;` passes `expr` to a by-value parameter of type `T`.
The same implicit conversions apply as in `return expr;` from a function returning `T`.
Write explicit conversions at the return site. For example, in a `task<std::string>`, copy a `std::string_view` with `co_return std::string( view );`.

The task then moves the parameter into result storage. This step can use an explicit move constructor.
If `T` has an explicit move constructor, `co_return T( args... );` initializes the parameter directly, but `co_return x;` for a local `T x` can copy or fail to compile.
Write `co_return T( std::move( x ) );` to move explicitly in that case.

In a `task<bool>`, returning a flag of type `std::optional<bool>` directly fails to compile.
Use `co_return flag.value_or( false );` to treat SQL NULL as false. To preserve SQL NULL, change the return type to `task<std::optional<bool>>` and use `co_return flag;`.

#### Returning borrowed values

A `task<T>` can return a borrowed value. Keep the underlying storage alive and valid through the caller's last use, including for views inside aggregates and containers.
The task destroys its frame before the caller receives the value, even with an immediate `co_await`.
The usual [restrictions on conversions from temporary results](Result.md#borrowing-and-temporaries) still apply inside a task.

> [!WARNING]
> Never return a view into storage that expires with the task or a temporary.
> If a local query result `r` is the last owner of its data, both `co_return r[ 0 ];` in a `task<row>` and `co_return r.as< std::string_view >();` in a `task<std::string_view>` compile but leave dangling views.
> In a `task<std::string_view>`, even `co_return r.as< std::string >();` borrows from a temporary string.

For a local query result, return a [self-contained value](Result-Type-Conversion.md#self-contained-and-borrowed-results) such as `std::string`, `std::vector<std::string>` or an [aggregate with owning members](#returning-an-aggregate).
To let the caller borrow, return the whole result with `task<result>` and `co_return r;`.
The caller can then use `r.as<std::string_view>()` or `r.as_container<std::vector<std::string_view>>()` while keeping [an owner of the data](Result.md#copying-moving-and-assigning-results) alive.

A task taking `result r` by value can return `r.at( 0 )` or a field from it if the caller retains a copy of `r` through the last use.
The same rule applies to `r.begin()` and the [borrowing typed view](Result.md#typed-iteration) from `r.iter< int >()`.
An iterator into a typed view also needs that particular view, so never return an iterator into a local typed view.
For lazy conversion, use `co_return std::move( r ).iter< int >();` with a non-const `r` and the owning view type as the task result.

For COPY, a task can return a `table_row`, `table_field` or raw chunk from a caller-owned reader.
After [startup](Nonblocking-COPY.md#copy-await-expressions), the caller can await this task.
Finish using the [returned bytes](Bulk-Transfer.md#what-invalidates-borrowed-data) before parsing the buffer, starting another read or drain, or destroying or overwriting the reader.

<!-- source: test/integration/task_copy.cpp -->
```c++
auto read_chunk( nonblocking_table_reader& reader ) -> task< std::string_view >
{
   co_return co_await reader.co_get_raw_data();
}
```

#### Type and alignment requirements

A non-void `T` must be complete before the first use of `task<T>`.
It must be an object type suitable for `std::optional<T>`, constructible from `T&&` and nothrow destructible.
Move-only types are supported. References are excluded.
A non-void result must satisfy `alignof( T ) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__` because both the task and an awaiting parent can store the result in their coroutine frames.

Even in a `task<void>`, avoid by-value parameters, local variables and temporaries that require stricter alignment.
Some compilers can misalign these objects in the coroutine frame, causing undefined behavior. taoPQ can check only the result type.
For an over-aligned type `X`, use `std::make_unique<X>( ... )` to construct the object outside the frame and return it as a `task<std::unique_ptr<X>>` if needed.

#### Returning an aggregate

[Register the aggregate](Aggregate-Support.md#registration) for the `r.as< person >()` conversion.
Include `<string>`, `<tao/pq.hpp>` and `<tao/pq/task.hpp>`.

<!-- source: test/integration/task_attempts.cpp -->
```c++
struct person
{
   int id;
   std::string name;
};

template<>
inline constexpr bool tao::pq::is_aggregate_result< person > = true;

auto load_person( tao::pq::connection& c ) -> tao::pq::task< person >
{
   const auto r = co_await c.execute_start( "SELECT 42, 'Ada'" );
   co_return r.as< person >();
}
```

The returned `person` owns the name `"Ada"` even after the local result `r` is destroyed.
Changing `name` to `std::string_view` would still compile, but the member would already dangle by the time the caller receives the `person`.

### Exceptions and recovery

Frame allocation and parameter construction can throw at the coroutine call.
An awaited operation's failure throws at the `co_await` expression, even after suspension.
A `try` block around `co_return` can catch exceptions from converting or storing the result.
The polling call moves the stored result out after the coroutine body has finished.
An uncaught exception propagates from the polling call. Completion, uncaught failure and failure to move out the final result all consume the task and destroy its frame.

To roll back after a failed query, save the exception and await rollback **outside** the `catch` block. C++ forbids `co_await` in a handler.
This example uses `<exception>` and names from `tao::pq`. It keeps [commit outcomes](Transaction.md#top-level-commit-outcomes) separate from failures during the work.

<!-- source: test/integration/task_attempts.cpp -->
```c++
auto divide( connection& c, int divisor ) -> task< int >
{
   const auto tr = co_await c.transaction_start();
   std::exception_ptr failure;
   int answer = 0;
   try {
      const auto r = co_await tr->execute_start(
         "SELECT 84 / $1::integer", divisor );
      answer = r.as< int >();
   }
   catch( ... ) {
      failure = std::current_exception();
   }
   if( failure ) {
      try {
         co_await tr->rollback_start();
      }
      catch( ... ) {
         c.close();  // Preserve the work error and discard the session.
      }
      std::rethrow_exception( failure );
   }
   co_await tr->commit_start();
   co_return answer;
}
```

With a zero divisor, successful rollback leaves the connection idle and the caller receives `division_by_zero`.
If [rollback fails](Transaction.md#rollback-outcomes), this example closes the connection and reports only the original error.

### Task deadlines and abandonment

The caller controls waits and [deadlines](Timeouts.md#deadlines-in-an-event-loop).
Check the deadline inside the coroutine before each start call. A single poll can submit several commands, and a start call can submit before `co_await` takes control.

Destroying or overwriting an unfinished task destroys its frame without resuming the body.
This abandons any pending child under that operation's rules and can close the connection.
The task makes no cancellation request. Destructors of objects in the frame still run and can block.

> [!WARNING]
> Abandoning a task during a write does not establish whether the write took effect.
> If you must [report a commit outcome on expiry](#handling-an-in-flight-commit), keep the transaction and drive `commit_start()` outside the task. Destroying a task cannot report that outcome.

### Yielding to the event loop

Use `co_await tao::pq::yield()` inside a task to give other work a chance to run while keeping local state in the coroutine.
`yield()` returns an object of unspecified type. The await expression has type `void`.

The [task groups](Task-Groups.md), [Asio adapters and example task drivers](Integrations.md#driving-a-task) schedule the next step automatically. In a custom driver, call `op.poll( tao::pq::stop_on_yield )`.
**Ordinary `poll()` continues inline through every yield.** For drivers limited to `poll()`, [schedule separate batches](#batch-tasks).

This task sums 512 integers and requests a break every 256 rows. It still reads the final COPY response after the second yield before returning `131328`.
Include `<tao/pq.hpp>` and `<tao/pq/task.hpp>`. The example uses `using namespace tao::pq;`.

<!-- source: test/framework/asio_task/main.cpp -->
```c++
auto sum_rows( connection& c ) -> task< int >
{
   auto reader = table_reader::start(
      c.direct(), "COPY (SELECT generate_series(1, 512)) TO STDOUT" );
   co_await reader.co_ready();

   int rows = 0;
   int total = 0;
   while( co_await reader.co_get_row() ) {
      total += reader.row().as< int >();
      if( ++rows == 256 ) {
         rows = 0;
         co_await tao::pq::yield();
      }
   }
   co_return total;
}
```

Yielding performs no I/O and cannot interrupt work between yield points.
Never loop on `yield()` waiting for another handler to make progress. There is no guarantee that the handler will run, and an ordinary poll could spin indefinitely.

Call `auto step = op.poll( tao::pq::stop_on_yield );` on a named task.
Both overloads start or resume the task on the calling thread and run through immediately completed operations.
The `stop_on_yield` tag tells this call to stop at the first explicit yield, even in a nested task. Exactly one of these queries returns `true`.

| Query on `task_step<T>` | Driver action |
|---|---|
| `step.completed()` | Consume the result. The task is inactive. |
| `step.yielded()` | Queue another poll for a later turn. Waiting for socket readiness can stall [buffered work](#buffered-data-and-fairness). |
| `step.waiting()` | Register a fresh `op.interest()` and follow the [socket wait rules](#polling-an-attempt). |

Keep the task alive and arrange only one continuation. Check the original deadline before resuming.
After a yield, either overload continues just after the `co_await`. Pass the tag again on each call that should stop at a yield.

For non-void `T`, the step owns the completed value. `step.value()` returns a reference valid for the lifetime of that value.
Use `std::move( step ).value()` to move it out. Avoid keeping a reference to the value of a temporary step.
Calling `value()` on an incomplete step throws `std::bad_optional_access`.
A completed `false` or empty optional is still a value. `task_step<void>` has no `value()` accessor.

<details class="custom-block details">
<summary>Declarations for yield(), stop_on_yield and task_step&lt;T&gt;</summary>

```c++
[[nodiscard]] constexpr auto yield() noexcept -> internal::task_yield;

struct stop_on_yield_t final
{
   explicit constexpr stop_on_yield_t() = default;
};

inline constexpr stop_on_yield_t stop_on_yield{};

// Member of task<T>
[[nodiscard]] auto poll( stop_on_yield_t ) & -> task_step< T >;

template< internal::task_result T >
class [[nodiscard]] task_step final
{
public:
   [[nodiscard]] auto completed() const noexcept -> bool;
   [[nodiscard]] auto yielded() const noexcept -> bool;
   [[nodiscard]] auto waiting() const noexcept -> bool;

   [[nodiscard]] auto value() & -> decltype( auto )  // T&
      requires( !std::same_as< T, void > );
   [[nodiscard]] auto value() const& -> decltype( auto )  // const T&
      requires( !std::same_as< T, void > );
   [[nodiscard]] auto value() && -> decltype( auto )  // T&&
      requires( !std::same_as< T, void > );
};
```

</details>

## Streaming a query

Use `stream_start()` for a single statement when you want to process rows in chunks and let taoPQ handle socket I/O.
Pass the [chunk size](Performance.md#choosing-a-chunk-size) separately from the SQL parameters.

```c++
auto stream = connection->stream_start(
   { .rows_per_chunk = 128 }, "SELECT generate_series(1, $1)", 100000 );
```

Call `stream.poll_next()` immediately on the named stream or use [`co_await stream.co_next()`](#awaiting-stream-results) inside a task.
The [multiplexed example](../example/multiplexed/main.cpp) shows how to share the loop with another transfer.

| Outcome | Next step |
|---|---|
| `std::nullopt` | Watch the current `stream.interest()` and resume on either requested event. |
| `tuples_chunk` | Process the owning [result](Result.md). Call `poll_next()` again before waiting, even after a short chunk. |
| Empty `tuples_ok` | The query succeeded, including when there were no rows. |
| `command_ok` | A command without a row set succeeded. |
| [SQL exception](Error-Handling.md#sql-errors) | Earlier chunks are provisional. [Recover](Transaction.md#recovering-after-a-processing-failure) before reuse. |

**Only a terminal response establishes the outcome.** A chunk leaves the stream active. Even after a short chunk, `poll_next()` can report a [deferred constraint violation](Transaction.md#recognizing-completion).
Yield between chunks for [fairness](#buffered-data-and-fairness) or [pause until the consumer has room](#consumer-backpressure).
Keep the application deadline active. A stream deliberately omits `poll()` so single-result helpers such as `complete()` cannot stop after the first chunk.

<details class="custom-block details">
<summary><code>connection-&gt;stream_start(options, statement, args...)</code> or <code>tr-&gt;stream_start(options, statement, args...) → query_stream</code></summary>

```c++
struct stream_options
{
   int rows_per_chunk = 0;
};

template< statement_type S, typename... As >
   requires internal::statement_parameters< As... >
[[nodiscard]] auto stream_start( const stream_options options,
                                 S&& statement, As&&... as ) -> query_stream;

// query_stream
[[nodiscard]] auto poll_next() & -> std::optional< result >;
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
```

Include `<tao/pq.hpp>`. The move-only `query_stream` supports nonthrowing move construction and move assignment.
Calling `poll_next()`, `interest()` or `make_cancel_handle()` on a moved-from or finished stream throws `std::logic_error`.

</details>

Supply a positive `int`. An omitted or nonpositive `rows_per_chunk` throws `std::invalid_argument` before submission.
The limit counts rows per result. Even with a limit of one, each data result has status `tuples_chunk`.
For pipelines, [drive the query manually](#driving-a-query).
If libpq rejects chunk mode after submission, taoPQ closes the connection and throws `tao::pq::error`. The statement may already have run.

The [submission, exclusive access and lifetime rules for a single statement](#running-one-statement) apply throughout the stream.
Each `poll_next()` checks buffered results before reading input and never waits for readiness.
The stream retains its transaction and any pool checkout through the terminal response. Keep your own transaction or savepoint handle if you need to commit or roll back.
Follow the [reuse rules after streaming](Transaction.md#reusing-a-connection-after-streaming) for pipeline entry and pool return.

To [stop early](Transaction.md#stopping-a-stream-early), optionally request cancellation with `stream.make_cancel_handle()` between polls.
Continue polling through the terminal response before starting rollback. Destroying or overwriting an active stream closes the connection without waiting, even after the last data chunk.

### Awaiting stream results

Inside a [taoPQ task](#composing-attempts-with-coroutines), keep the stream in a local variable and await one result at a time.
This example sums the integers from 1 to 1,000. It returns `500500` only after the query succeeds.

```c++
#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

auto sum( tao::pq::connection& c ) -> tao::pq::task< int >
{
   auto stream = c.stream_start(
      { .rows_per_chunk = 128 },
      "SELECT generate_series(1, $1)", 1000 );

   int total = 0;
   while( true ) {
      const auto r = co_await stream.co_next();
      // Even a short chunk can be followed by a SQL error.
      if( r.status() != tao::pq::result_status::tuples_chunk ) {
         co_return total;
      }
      for( const int value : r.iter< int >() ) {
         total += value;
      }
   }
}
```

```c++
// query_stream
[[nodiscard]] auto co_next() & noexcept;
```

`co_next()` returns an operation of unspecified type that borrows a non-const lvalue stream. Creating the operation performs no I/O.
Await the operation directly with `co_await stream.co_next()`. The task calls `poll_next()` immediately and suspends only when it needs I/O.
The await expression returns an owning `result` with the [same statuses as manual polling](#streaming-a-query), including the final empty `tuples_ok` or `command_ok`.
Errors propagate at the await expression. Awaiting a finished or moved-from stream throws `std::logic_error`.

Keep the stream alive and in place until the await finishes. Only one operation may advance the stream at a time.
If the task owns an active stream, an early return, an uncaught exception or task abandonment destroys the stream and closes its connection.
If the caller owns the stream, abandoning the task ends the borrow. The caller can resume the stream or [stop it early](Transaction.md#stopping-a-stream-early).

**Fairness.** A single `task::poll()` can process many chunks, even the entire stream, without returning to the event loop.
`rows_per_chunk` bounds each result. Check application deadlines between chunks.
For a fixed budget of chunks per turn, [yield between chunks](#yielding-to-the-event-loop), [drive one task per batch](#batch-tasks) or use `poll_next()` directly and [post a continuation](#buffered-data-and-fairness) when the budget runs out.

## Driving a query

Use `send()` when you need to queue pipeline commands or control I/O yourself.
Keep the same handle for submission and retrieval across callbacks. For an explicit transaction, [poll its start attempt](Transaction.md#nonblocking-control) first and retain the transaction until commit or rollback.

| Query | Handle | Submit | Read |
|---|---|---|---|
| One statement | `tr` from `connection->direct()` for autocommit or the current transaction | `tr->send(...)` | `tr->try_get_result()` |
| [Pipeline](Pipeline.md#pipeline-ownership) | `pl` from `connection->pipeline()` or `tr->pipeline()` | `pl->send(...)` | `pl->try_get_result()` |

1. Check the submission deadline before each `send()`. In a pipeline, call `pl->sync()` at each [group boundary](Pipeline.md#transactions-and-synchronization). For intermediate results within a group, use [`pl->send_flush_request()`](Pipeline.md#pipeline-flush-requests).
2. If you want to stream the next query, [select chunk mode](Transaction.md#streaming-query-results) before reading input. Call [`connection->try_flush()`](#manual-socket-operations) without waiting for a socket event. A return value of `false` means output remains buffered.
3. If [`has_pending_result()`](Transaction.md#pending-results) is true, call [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) on the same handle you used for `send()`, even if no socket event has fired.
4. While driving the query, watch for reading whenever more input is needed. While output remains, watch for both reading and writing. When readable, call `consume_input()` before advancing again. When writable, advance again to retry the flush.
5. Process each result. If you expect more results, try the buffered input again before waiting. For a pipeline, consume all [expected commands and markers](Pipeline.md#nonblocking-retrieval) and call `pl->finish()` before using the parent transaction again.

For an ordinary single-result query, call `advance()` with `readable = false` initially and on write-only events.
On read readiness, hangup or socket error, pass `readable = true` so `consume_input()` can read any remaining data or report a failure.

```c++
auto advance( tao::pq::transaction& tr,
              bool readable,
              bool& watch_write )
   -> std::optional< tao::pq::result >
{
   const auto c = tr.connection();
   if( readable ) {
      c->consume_input();
   }

   watch_write = !c->try_flush();
   return tr.try_get_result();
}
```

| Return from `advance()` | Next step |
|---|---|
| A result, even with zero rows | Remove the watch and process the result. |
| `std::nullopt` and `watch_write == false` | Watch for reading only. |
| `std::nullopt` and `watch_write == true` | Watch for reading and writing. Resume on either event. |

While the response is pending, keep the same transaction and resume without resending.

PostgreSQL may need to send data before it can read the rest of a query. Watching exclusively for writing can stall both ends.
Remove write interest once the output buffer is empty to avoid a busy loop. At that point you can [pause a stream for a slow consumer](#consumer-backpressure). See [libpq's asynchronous command interface](https://www.postgresql.org/docs/17/libpq-async.html).

For a [stream](Transaction.md#streaming-query-results) or [pipeline](Pipeline.md#pipeline-mode), follow the [buffered data and fairness rules](#buffered-data-and-fairness) after each result.

On a [transport failure](#manual-socket-operations), remove registrations and release the failed connection.
For a pipeline on an open connection, [drain outstanding responses](Pipeline.md#draining-a-pipeline) and leave pipeline mode before starting rollback.
If a server error aborts an explicit transaction, call [`tr->rollback_start()`](Transaction.md#nonblocking-control) and [poll the attempt](#polling-an-attempt) to completion before reusing the connection.
For an error inside a savepoint, [drive `child->rollback_start()` to completion](Transaction.md#nonblocking-savepoint-recovery) before continuing through the parent.

## Managing sockets and lifetimes

> [!WARNING]
> The socket is borrowed. Never close it yourself. Remove registrations before closing or releasing the connection.

Keep an owning reference to each transaction until you explicitly finish it. A pipeline or COPY operation can temporarily keep its parent alive.
If completion releases the [last owner of a transaction that needs rollback](Transaction.md#mixing-synchronous-and-nonblocking-operations), taoPQ closes the connection and reports `transaction.abandoned`.
Keep the objects in use [alive throughout each call](Callbacks.md#lifetime-during-calls). Callbacks and parameter conversions run synchronously on the calling thread. Blocking work in either can stall the event loop.

Synchronous pool checkout, synchronous transaction and prepared statement methods, synchronous COPY and automatic rollback of synchronously created transactions can still wait.
[Transactions and savepoints started nonblockingly](Transaction.md#transaction-destruction) close the connection if abandoned.

### Attempt lifetime

Each attempt exclusively owns its operation. Serialize access to the handle.
You can move it between calls, even while waiting for I/O. The move preserves the operation's state.
If the previous poll requested I/O, [wait for readiness](#polling-an-attempt) before polling again. You can wait before or after the move.
Keep the handle alive and in place throughout each call. Callbacks must not move, overwrite or destroy the active handle.
If a callback requests abandonment, record the request and let `poll()` finish. Handle any result or exception. If the operation is still pending, remove its registrations before destroying the handle.

Success and terminal failures consume single-operation attempts.
Calling `poll()` or `interest()` on a moved-from or consumed attempt throws `std::logic_error`.
For COPY, successful startup leaves the handle ready for transfer. When a later step needs I/O, use `interest()` and repeat that step.
Keeping a completed query attempt, query stream, prepared statement attempt, transaction attempt or COPY handle alive does not retain a pool checkout. A transaction returned by a successful start still owns its connection.
See each operation's documentation for abandonment and recovery, especially [commit outcomes](Transaction.md#ownership-and-recovery).

## Readiness and event triggering

**Prefer level-triggered readiness.** After an incomplete step, your adapter must resume the operation if any requested event is already ready or becomes ready later.
An incomplete `poll()` does not guarantee that the socket reached `EAGAIN`. For example, [libpq can return from an input read](https://github.com/postgres/postgres/blob/REL_17_STABLE/src/interfaces/libpq/fe-misc.c#L675-L695) while more bytes remain readable. A persistent edge-triggered watch may then see no further transition.

| Mechanism | After an incomplete step |
|---|---|
| `select()`, `poll()`, `PQsocketPoll()` or level-triggered `epoll` | Wait again with the current descriptor and flags. The wait checks existing readiness. |
| One-shot registration | Rearm after each delivery, even for unchanged interests. |
| Edge-triggered registration | Use a registration that reevaluates current readiness, or arm first and then recheck readiness. If ready, queue a continuation and coalesce duplicate notifications. |

One-shot controls how many notifications a registration delivers. Edge triggering controls when it delivers them. If both apply, satisfy both rules.
On Linux, [`epoll`](https://man7.org/linux/man-pages/man7/epoll.7.html) reevaluates readiness when you rearm an existing `EPOLLONESHOT` watch with `EPOLL_CTL_MOD`. Register a replacement socket separately.
Never read the borrowed socket directly. [`PQconsumeInput()`](https://www.postgresql.org/docs/17/libpq-async.html#LIBPQ-PQCONSUMEINPUT) reports success or failure, so looping until it returns zero would wait for an error.

### One-shot adapter

This pseudocode assumes a one-shot watch that checks current readiness and queues callbacks for later dispatch. Call `advance()` once immediately. Keep the attempt and a deadline timer in the operation's state.
Use this pattern for attempts that can be abandoned on expiry. Handle [a submitted commit](Transaction.md#ownership-and-recovery) separately.

```pseudocode
advance():
    disable_previous_watch()
    try:
        check_deadline(deadline)
        value = attempt.poll()
        if complete(value):
            finish(value)
            return
        interest = attempt.interest()
        watch_once(
            interest.socket, interest.read,
            interest.write, advance)
    catch error:
        fail(error)
```

Resume on either requested event. On hangup or socket error, let the operation observe the connection state.
Serialize callbacks for each operation. On completion, failure or abandonment, cancel the watch and timer before releasing the attempt.
Queued callbacks can outlive a registration. Use a weak reference to the operation and a registration generation number to ignore stale callbacks, including after descriptor reuse.

### Buffered data and fairness

**Nonblocking operations avoid waiting for socket readiness. They have no fixed work or execution-time bound.**
One call can process a large amount of data when the socket stays ready or libpq has buffered input. Allocations, conversions and application callbacks run on the calling thread.

| Operation | Work in one call | How to limit the work |
|---|---|---|
| `send()` | Convert and submit all parameters | Bound parameter sizes |
| [`poll_next()`](#streaming-a-query) | Flush, read input and deliver at most one result | Bound rows per chunk and chunks per turn |
| `task::poll()` during [streaming](#awaiting-stream-results) or [COPY](Nonblocking-COPY.md#copy-await-expressions) | Up to the entire transfer | Pair [`co_await yield()`](#yielding-to-the-event-loop) in the task with `poll( stop_on_yield )` in the driver, use [batch tasks](#batch-tasks) or poll [streams](#streaming-a-query) or [COPY](Nonblocking-COPY.md#work-per-turn) directly |
| `try_get_result()` | Process a large result and deliver notifications | [Stream rows in chunks](Transaction.md#streaming-query-results) and limit the number processed per turn |
| COPY `try_get_row()` | Parse a complete row | [Limit work per turn](Nonblocking-COPY.md#work-per-turn) and account for large fields |
| COPY `insert()`, `insert_raw()`, writer `poll()` and `try_finish()` | Serialize, copy or finish sending an insertion across multiple chunks | [Bound input sizes](Bulk-Transfer.md#bounding-application-memory) and [write in batches](Nonblocking-COPY.md#writing-in-batches) |
| COPY `try_drain()` | Discard all available COPY data | [Discard raw chunks incrementally](Nonblocking-COPY.md#reading-in-batches) |
| Rollback attempt `poll()` | Drain buffered results before sending rollback SQL | When practical, consume pending results in batches before starting [rollback](Transaction.md#nonblocking-transaction-control) |
| Notification delivery | Invoke handlers for all available notifications | Keep handlers short and queue expensive work separately |
| [Pool checkout](Connection-Pool.md#nonblocking-checkout) | Inspect and discard multiple idle connections | Limit the idle pool size and keep validation cheap |

If you process one chunk per turn, [choose a chunk size](Performance.md#choosing-a-chunk-size) that keeps other operations responsive.
An application budget controls when to yield **between calls**. It cannot interrupt a single large conversion, a rollback poll or a batch of callbacks inside taoPQ.

Socket readiness only describes the operating system's buffers. libpq may already hold more rows, pipeline results, COPY data or notifications even when the socket is quiet.
When the consumer has capacity, try the next expected item before waiting for socket readiness. Respect [per-query chunk mode selection](Pipeline.md#selecting-chunk-mode) before parsing the next pipeline response.
For example, a callback can process up to 64 rows. If it reaches that budget, post a continuation to the event loop so other work gets a turn.
The continuation should try buffered work immediately. Register socket interest only when the step needs I/O. Repeatedly polling an incomplete operation without checking readiness can spin.

### Batch tasks

Prefer [explicit yields](#yielding-to-the-event-loop) within one task when the driver supports them.
Use separate tasks when the caller needs control between batches or the driver only calls `poll()`.

Let each task borrow the stream or COPY handle and process a bounded number of chunks, rows or bytes.
Drive it through any socket waits. At the limit, **post the next batch** even if the socket is quiet. libpq may already have buffered data.
The [Boost.Asio example](Integrations.md#copy-batches-in-boostasio) gets this scheduling step from the adapter. A taoPQ parent can await all batches in one poll unless it yields. Each batch creates a new coroutine frame.

### Consumer backpressure

A per-turn budget gives other operations a chance to run. A slow consumer can still accumulate more work than it can process.
Use backpressure to pause the producer until the consumer has room again.

| Why processing stopped | How to resume |
|---|---|
| The turn budget ran out | Post a continuation for a later turn. |
| The consumer is full | Wait for capacity, then post a continuation. |
| libpq needs more input | Wait for socket readiness, then read input. |

#### Where data accumulates

```text
PostgreSQL → socket buffers
                  ↓ consume_input()
             libpq input buffer
                  ↓ try_get_result()
             result or chunk
                  ↓ application
             bounded queue → consumer
```

The diagram shows manual I/O. A `query_stream` handles both steps in `poll_next()`.
If you keep reading while delivery is paused, data can accumulate in libpq.
Suspending reads lets transport flow control slow the sender. Data already buffered still occupies memory.

Bound the queue by the amount of work you can retain. Consider a [byte budget](Performance.md#memory-consumption) alongside an item count when row sizes vary.
Resuming below a lower threshold can avoid repeatedly pausing and restarting as each item leaves the queue.

#### Pausing and resuming a stream

This pseudocode uses a [`query_stream`](#streaming-a-query) for a `SELECT`.
The consumer accepts whole chunks. This stream is the only producer for its queue.

Call `advance()` immediately. The application helper `has_room_or_notify(advance)` checks for space for one chunk.
If full, it arranges to post `advance()` when space returns and reports false. Coordinate the check and registration so a wakeup cannot be lost.
Use [one-shot watches](#readiness-and-event-triggering) that check current readiness when armed. While waiting for capacity, leave the read watch disarmed.

```pseudocode
advance():
    repeat up to 4 times:
        check_deadline()
        if not has_room_or_notify(advance):
            return
        chunk = stream.poll_next()
        if chunk is pending:
            watch_once(stream.interest(), advance)
            return
        if chunk.status() == tuples_ok:
            finish()
            return
        consumer.accept(chunk)
    post(advance)
```

> [!IMPORTANT]
> **Resume with buffered work.** When capacity returns, post `advance()` so it calls `poll_next()` before waiting for another socket event. libpq may already hold the next chunk or the final result even when the socket is quiet.

Serialize delivery and capacity checks on the event-loop thread. If other producers share the queue, reserve space before taking a chunk and release unused reservations.
Keep the stream alive through the final empty `tuples_ok` result. A late server error can still follow delivered rows.
On completion, failure or abandonment, remove the stream’s watches, timer and capacity notification. Ignore [stale callbacks](#one-shot-adapter), including queued continuations.
On failure, stop normal delivery and [recover or close the connection](Error-Handling.md#recovering-nonblocking-operations).

#### Partially consumed chunks

If the consumer accepts only 20 rows of a 256-row chunk, keep the result and the index of the next row.
Resume at row 21 before requesting another chunk. Release the result once the last row has been processed and no borrowed values remain in use.

Rows, fields and string views [borrow the result's storage](Performance.md#keeping-results-alive). A copy of the result shares ownership of the entire chunk.
For small values needed later or on another thread, consider copying just those values into owning types.
A [COPY reader](Nonblocking-COPY.md#reading-in-batches) has different lifetime rules. Copy borrowed data before advancing the reader.

#### Deadlines and pending output

Keep the [deadline timer](#notifications-and-deadlines) active throughout a pause. The stream still occupies its connection, and a database transaction can retain locks and a snapshot.
PostgreSQL can continue working, and you may only observe a server error when you resume reading.

If the consumer stops permanently, [choose how to end the stream](Transaction.md#stopping-a-stream-early). On expiry, follow your [cancellation or abandonment policy](#execution-and-cleanup-deadlines).
During graceful cancellation, resume reading and [drain unwanted chunks](Transaction.md#draining-outstanding-results) within the cleanup budget even if the consumer is still full.

| Operation | How to keep making progress |
|---|---|
| Query with pending output | Keep watching for both reading and writing until [flushing completes](#driving-a-query). |
| [Pipeline](Pipeline.md#backpressure-in-an-event-loop) | [Limit outstanding work](Pipeline.md#bounding-outstanding-work) and service both reads and writes while output is pending. |
| [COPY reader](Nonblocking-COPY.md#reading-in-batches) | Pause when the consumer is full. Resume from buffered data when capacity returns. |
| [COPY writer](Nonblocking-COPY.md#writing-in-batches) | Pause the producer until `writer.poll()` returns true. libpq may still buffer data. |
| [Ordinary query attempt](#running-one-statement) | Limit concurrent queries and result sizes. Each attempt delivers a complete result. |

## Multiple concurrent operations

The [multiplexed example](../example/multiplexed/main.cpp) opens two connections concurrently on one thread.
One streams query results in chunks while the other reads COPY rows. The loop gives each ready connection a turn until both transfers finish.

The [nonblocking pool example](../example/nonblocking_pool/main.cpp) uses two reusable slots to [schedule six independent queries](Connection-Pool.md#scheduling-more-requests-than-connections).
Each slot drives checkout and query execution before accepting another request.

Both examples and the [cancellation example](../example/cancellation/main.cpp) share a [polling helper](../example/poll.hpp) that uses `poll()` on POSIX and `WSAPoll()` on Windows. It is not installed with taoPQ.
Each operation starts ready. Give every ready operation one turn, then rebuild the list of sockets.

| Outcome of one step | Next turn |
|---|---|
| An attempt or stream needs I/O | Copy its current `interest()`, including the descriptor. Resume on either requested event, error or hangup. |
| A manual query needs I/O | Watch for input and, if `try_flush()` returns `false`, also for writable space. Call `consume_input()` on read readiness and retry the flush on write readiness. |
| The processing budget is exhausted | Keep the operation ready. Check the other sockets with a zero timeout before continuing locally. |
| Work completes or fails | Remove the registration before releasing the operation and its owners. |

In `multiplexed`, `batch_size` sets the query chunk size and the [COPY row limit](Nonblocking-COPY.md#reading-in-batches). Each transfer can process up to 128 rows per turn.
`read_chunk()` converts the current chunk with `iter<int>()` and leaves the stream ready for another turn. It waits only when `poll_next()` returns `std::nullopt`.
The loop borrows the operation records for one call to `next_turn()`. Each record stores a copy of the requested events and a borrowed descriptor. Keep the corresponding attempt, connection and transaction alive.
The loop dispatches readiness to the original records before running any application code. It retains no descriptor list across turns, so an old event cannot be delivered to a new owner of the same descriptor.

Check the earliest active deadline on every turn, even during continuous progress. With no local work, wait only until that deadline. Recompute the remaining time after an interrupted wait.
The multiplexed and nonblocking pool examples each give the whole batch ten seconds and exit on failure. If requests must fail independently, give each its own deadline and handle expiry or failure for the affected operation. Remove its watch, then [recover or close its connection](Error-Handling.md#recovering-nonblocking-operations) and continue servicing the others.
An expired application deadline does not cancel server work automatically.

[Graceful cancellation](#execution-and-cleanup-deadlines) needs a separate registration for the cancellation attempt.
A [nonblocking pool checkout](Connection-Pool.md#choosing-a-checkout-method) can complete on the first poll without any socket registration.

## Notifications and deadlines

For an [idle listening connection](Notifications.md#receiving-a-notification), process any buffered notifications with `dispatch_notifications()` before waiting.
On read readiness, call `read_and_dispatch_notifications()`, or call `consume_input()` followed by `dispatch_notifications()`.
These explicit delivery calls propagate handler exceptions. During queries, `poll_next()` and `try_get_result()` use [automatic delivery](Notifications.md#asynchronous-notifications) and save handler failures separately.
Callbacks, including logging and notice handlers, run synchronously. Keep them short and avoid blocking I/O.

Use your own timer. A zero [connection timeout](Connection.md#timeouts) can still close the connection on a blocking operation.
Decide what expiry means for your application. The [event-loop example](../example/event_loop/main.cpp) and [COPY example](../example/nonblocking_copy/main.cpp) use one absolute deadline for all three decisions, with no extra time for cleanup.

| Policy | What the examples do |
|---|---|
| Wait deadline | Check the time before and after each socket wait. Pass the original deadline to every wait. |
| Submission deadline | Check before starting each operation, including `commit_start()`. Skip optional cleanup when time has run out. |
| Hard deadline | Stop advancing ordinary work, abandon unfinished attempts and close the connection when needed. For a [submitted commit](#handling-an-in-flight-commit), close and poll once more to report the outcome. |

The event-loop and COPY examples use [`check_deadline()` and `complete()`](#waiting-in-the-examples) from `example/attempt.hpp`. The multiplexed and nonblocking pool examples share `check_deadline()` from [`poll.hpp`](../example/poll.hpp).
Check the deadline **before** calling a start function. C++ evaluates `transaction_start()` before entering `complete()`, so its first deadline check may come after submission.

```c++
check_deadline( deadline );
const auto tr = complete(
   connection->transaction_start(), deadline );
```

Check the deadline during [buffered processing](#buffered-data-and-fairness) too. A series of immediately successful calls can run without a single socket wait.
These checks are cooperative. They cannot interrupt a libpq call, conversion or callback already executing.

### Handling an in-flight commit

Handle exceptions from `commit_start()` as well as `poll()`. Keep the attempt until it reports the [commit outcome](Transaction.md#top-level-commit-outcomes).
On a hard deadline or wait failure, remove any socket registrations, close the connection and poll once more. A confirmation recorded before cleanup can still determine the result.

The [event-loop example](../example/event_loop/transaction.hpp) waits directly on the socket. Its `finish()` helper drives the submitted attempt as follows.

<!-- source: example/event_loop/transaction.hpp -->
```c++
while( true ) {
   // Once submitted, let the attempt report its outcome even on expiry.
   if( expired( deadline ) ) {
      c.close();
   }

   if( attempt.poll() ) {
      return;
   }

   try {
      wait_for_socket( attempt.interest(), deadline );
   }
   catch( ... ) {
      // Give the attempt a chance to report a confirmed or uncertain COMMIT.
      c.close();
      (void)attempt.poll();
      return;
   }
}
```

### Execution and cleanup deadlines

To allow [graceful cancellation](Cancellation.md#graceful-cancellation), reserve time for dispatch, the original response and any rollback.
The [cancellation example](../example/cancellation/main.cpp) gives the query one second to run and reserves five more seconds for cleanup. Here are the [same deadlines](Timeouts.md#execution-and-cleanup-deadlines) expressed with a steady clock.

```c++
using namespace std::chrono_literals;

const auto execution_deadline = std::chrono::steady_clock::now() + 1s;
const auto cleanup_deadline = execution_deadline + 5s;
```

Arm the execution timer at submission and switch to the cleanup timer when cancellation begins, even if neither socket is ready. At the execution deadline, stop submitting ordinary work and start cancellation if the query is still pending.
Keep the original cleanup deadline throughout recovery. If both deadlines coincide, skip cancellation and abandon the pending query immediately, as the [framework examples](Integrations.md) do.

The runnable example uses absolute deadlines in libpq microseconds with `PQsocketPoll()` during execution and [`next_turn()`](../example/poll.hpp) for the two sockets during cleanup.

This pseudocode assumes a pending `query_attempt`. Serialize its callbacks with the timer and cancellation callbacks.
To advance an attempt, remove its previous watch, poll once and register its new `interest()` if still pending.
Save terminal results and exceptions separately for each attempt.

```text
on user cancellation or execution deadline:
    if query is pending and cancellation has not started:
        switch to the cleanup timer
        try to start dispatch with query.make_cancel_handle().cancel_start()
        if started, advance cancellation immediately
        otherwise save the creation or dispatch error

on socket readiness:
    advance the attempt that owns this watch

once the query and any cancellation attempt have finished:
    if reuse is unsafe, discard the connection
    else if rollback is needed, start it and advance it immediately
    wait for any pending rollback through readiness callbacks
    deliver the saved query outcome and report any cleanup failure

on cleanup deadline with unfinished work:
    remove watches and timers
    close the connection and abandon unfinished attempts
    report any known query outcome and the cleanup timeout
```

Check the cleanup deadline before advancing or starting work, including rollback. Give it priority when readiness and expiry coincide.
On normal completion, remove the timers and any remaining watches before delivering the outcome.
If the query connection fails, rollback fails or a late cancellation could affect later work, [discard the connection](Cancellation.md#recovering-the-connection).
Closing it cannot establish whether a write took effect. For a submitted commit, follow the [commit recovery rules](#handling-an-in-flight-commit).

## Operation reference

[Start functions](#start-functions) · [Socket interest](#socket-interest) · [Manual socket I/O](#manual-socket-operations)

### Start functions

Use the same protocol for every attempt and for COPY startup.
A query stream can deliver multiple results. Use `poll_next()` or [`co_await stream.co_next()`](#awaiting-stream-results) for each one.

| Start | Handle | Ready result |
|---|---|---|
| [`connection::connect_start`](Connection.md#nonblocking-connection-establishment) | `connection_attempt` | Shared connection |
| [`pool->connection_start`](Connection-Pool.md#nonblocking-checkout) | `connection_pool_attempt` | Shared connection |
| [`transaction_start` or `subtransaction_start`](Transaction.md#nonblocking-control) | `transaction_attempt` | Shared transaction |
| [`commit_start` or `rollback_start`](Transaction.md#nonblocking-control) | `transaction_finish_attempt` | `true` |
| [`execute_start`](#running-one-statement) | `query_attempt` | Optional with `result` |
| [`stream_start`](#streaming-a-query) | `query_stream` | One chunk or terminal result |
| [`prepare_start`](Prepared-Statements.md#nonblocking-prepared-statement-management) | `prepare_attempt` | Optional with `prepared` |
| [`describe_start`](Prepared-Statements.md#nonblocking-prepared-statement-management) | `describe_attempt` | Optional with `result` |
| [`deallocate_start`](Prepared-Statements.md#nonblocking-prepared-statement-management) | `deallocate_attempt` | `true` |
| [`cancel_start`](Cancellation.md#nonblocking-cancellation-dispatch) | `cancel_attempt` | `true` for dispatch |
| [`table_reader::start`](Nonblocking-COPY.md#starting-a-transfer) | `nonblocking_table_reader` | `true` for startup |
| [`table_writer::start`](Nonblocking-COPY.md#starting-a-transfer) | `nonblocking_table_writer` | `true` for startup |

Shared results are `std::shared_ptr<connection>` or `std::shared_ptr<transaction>`. Optional results are `std::optional<prepared>` or `std::optional<result>`.
After cancellation dispatch, still read the original query response. After COPY startup, continue with the transfer.

### Socket interest

Include `<tao/pq.hpp>` or the individual attempt header.
The value returned by `interest() const` is defined in `<tao/pq/socket_interest.hpp>`.

```c++
namespace tao::pq
{
   struct socket_interest
   {
      int socket;
      bool read;
      bool write;
   };
}
```

| Operation | Requested events |
| --- | --- |
| [Connection](Connection.md#nonblocking-connection-establishment), [pool checkout](Connection-Pool.md#nonblocking-checkout), [cancellation](Cancellation.md#nonblocking-cancellation-dispatch) | Write initially, then read or write for establishment and cancellation. An idle checkout completes immediately unless [reset](Connection-Pool.md#resetting-sessions-on-checkout) is required. Reset requests read, plus write while output needs flushing. |
| [Query](#running-one-statement), [transaction control](Transaction.md#nonblocking-transaction-control), [prepared statements](Prepared-Statements.md#nonblocking-prepared-statement-management), [COPY](Nonblocking-COPY.md#nonblocking-copy) | Read, plus write while output needs flushing. |

### Manual socket operations

Use these operations on the connection that owns the pending query.
Competing manual I/O during an exclusive attempt or COPY operation throws `std::logic_error`.

```c++
// connection
[[nodiscard]] auto socket() const -> int;
[[nodiscard]] auto try_flush() -> bool;
void consume_input();
[[nodiscard]] auto is_busy() const -> bool;
```

| Call | Effect without waiting for readiness |
|---|---|
| `socket() const → int` | Borrow the descriptor. A missing descriptor raises `tao::pq::connection_error`, including after closure. |
| `try_flush() → bool` | `true` when all output has been written, `false` when the socket still needs write readiness. |
| `consume_input() → void` | Read available input into libpq. Call on read readiness even when output is pending. |
| `is_busy() const → bool` | [Check whether libpq needs more input](Session.md#checking-status). This can process buffered data. |
| `try_get_result() → std::optional<result>` | On the current transaction or pipeline, [consume one available result](Transaction.md#nonblocking-result-retrieval) or report that work is pending. |

An empty output buffer does not confirm that PostgreSQL received, executed or committed a command.
`try_flush()` and `consume_input()` require [protocol access](Callbacks.md#callback-reentrancy). A conflict throws `std::logic_error`.

If libpq reports a [transport failure](Error-Handling.md#transport-failures) during `try_flush()` or `consume_input()`, taoPQ invalidates the connection before the exception reaches you.
Remove socket registrations and release the failed connection. Its `underlying_raw_ptr()` is now null. Calling either method on a closed connection throws `tao::pq::connection_error` without invoking libpq.

## Waiting in the examples

The examples can wait on a single socket with `PQsocketPoll()`. In an event loop, [register the requested events](#readiness-and-event-triggering) and resume from a callback.
This example uses [`complete()` and `check_deadline()`](../example/attempt.hpp) from the examples. Include `<tao/pq.hpp>` and the helper header. Supply a [connection string](Connection.md#connection-strings) as `info` and an absolute `deadline` in libpq microseconds.

```c++
check_deadline( deadline );
auto attempt = tao::pq::connection::connect_start( info );
const auto connection = complete( attempt, deadline );
check_deadline( deadline );
```

`check_deadline()` throws `std::runtime_error` on expiry.
`wait_for_socket()` checks the deadline before and after the blocking `PQsocketPoll()` call.
`complete()` polls immediately and checks the deadline even when no wait is needed.
It unwraps a successful optional and returns other completion values directly.

Check the deadline **before** calling a start function. It can submit work before `complete()` gets control.
Use [separate handling for an in-flight commit](#handling-an-in-flight-commit) to preserve its outcome.

<!-- source: example/attempt.hpp -->
```c++
auto complete( auto&& attempt,
               const pg_usec_time_t deadline )
{
   while( true ) {
      check_deadline( deadline );

      // An attempt can finish on the first poll without a socket wait.
      if( auto value = attempt.poll() ) {
         if constexpr( requires { value.has_value(); } ) {
            using value_type = typename decltype( value )::value_type;
            return value_type( std::move( *value ) );
         }
         else {
            return value;
         }
      }

      // Each poll can change the socket and flags.
      wait_for_socket( attempt.interest(), deadline );
   }
}
```

Only the example's `wait_for_socket()` waits for readiness. In an event loop, retain the attempt and resume from a readiness callback. Manage your own deadline.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
