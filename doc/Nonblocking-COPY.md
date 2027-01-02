# Nonblocking COPY

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use `table_reader::start()` and `table_writer::start()` for an [event loop](Event-Loop.md#event-loop).
They return move-only `nonblocking_table_reader` and `nonblocking_table_writer` handles. Each handle owns its transfer exclusively.
You can [await each step in a coroutine](#awaiting-copy-operations) or [poll the handle directly](#operations).
The [runnable example](../example/nonblocking_copy/main.cpp) uses [`execute_start()`](Event-Loop.md#running-one-statement) to create a temporary table, then writes and reads 100,000 rows with COPY under the same deadline.

[Choose a transfer strategy](Bulk-Transfer.md#choosing-a-bulk-transfer-strategy) · [Compare execution models](Bulk-Transfer.md#choosing-blocking-or-nonblocking-copy) · [Start a transfer](#starting-a-transfer) · [Read rows](#reading-without-waiting) · [Write rows](#writing-without-waiting) · [Batch writes](#writing-in-batches) · [Stop early](#stopping-a-transfer) · [Recovery](#copy-ownership-and-recovery)

## Operations

See the [transfer lifecycle](Bulk-Transfer.md#transfer-lifecycle) for completion and transaction boundaries. Check the [COPY preconditions](Bulk-Transfer.md#starting-a-transfer) and [format rules](Bulk-Transfer.md#copy-format-and-encoding).
For a current transaction `tr`, `table_reader::start(tr, statement)` returns `nonblocking_table_reader`. `table_writer::start` takes the same arguments and returns `nonblocking_table_writer`.
Keep the reader or writer in a named variable. `poll()`, the COPY `try_*()` methods, `parse_row()`, `insert()` and `insert_raw()` require a non-const lvalue handle.
For manual polling, call `poll()` immediately for startup. When a step is pending, use `interest() const → socket_interest`, wait for the requested readiness and resume with the method below.
After progress, try the next step before waiting again. After startup, `columns() const` returns `std::size_t`.

| Step | Resume with |
|---|---|
| Reader or writer startup | `poll()` |
| Typed read | `try_get_row()` |
| Raw read | `try_get_raw_data()` |
| Drain | `try_drain()` |
| Insertion | `poll()` before inserting again. Never repeat the insertion. |
| Finish writing | `try_finish()` |
| Abort | `try_abort()` |

Use `poll()` only for startup and writer progress. After you call `try_drain()`, `try_finish()` or `try_abort()`, keep using that operation to advance the transfer until it completes.
You can [prepare cancellation](Cancellation.md#creating-a-cancellation-handle) between steps without changing which step to resume.

### Reading

| Reader method | Pending | Progress or completion |
|---|---|---|
| [`try_get_row()`](#reading-without-waiting) | `copy_read_status::pending` | `row` delivers a row. `done` confirms completion. |
| [`try_get_raw_data()`](#reading-without-waiting) | `std::nullopt` | A nonempty view borrows a chunk. An engaged optional with an empty view confirms completion. |
| [`try_drain()`](#reading-without-waiting) | `false` | `true` after discarding all remaining data and checking the response |

For local reader access use `parse_row() & → bool`, `has_row() const noexcept → bool` and `row() const& → table_row`.
The [COPY borrowing rules](Bulk-Transfer.md#ownership-and-lifetimes) apply. See [ownership and recovery](#copy-ownership-and-recovery) before moving or discarding a handle.

### Writing

| Writer method | Pending | Progress or completion |
|---|---|---|
| [`insert(values...)`, `insert_raw(text or binary_view)`](#writing-without-waiting) | `poll()` returns `false` | Insertion returns `void`. `poll()` returning `true` permits another insertion. |
| [`try_finish()`](#writing-without-waiting) | `std::nullopt` | An engaged optional confirms success, even when the row count is zero. |
| [`try_abort()`](#writing-without-waiting) | `false` | `true` after accepted abort |

## Starting a transfer

<details class="custom-block details">
<summary><code>table_reader::start(tr, statement) → nonblocking_table_reader</code></summary>

```c++
template< statement_type S >
[[nodiscard]] static auto start(
   const std::shared_ptr< transaction >& parent,
   S&& statement ) -> nonblocking_table_reader;
```

</details>

<details class="custom-block details">
<summary><code>table_writer::start(tr, statement) → nonblocking_table_writer</code></summary>

```c++
template< statement_type S >
[[nodiscard]] static auto start(
   const std::shared_ptr< transaction >& parent,
   S&& statement ) -> nonblocking_table_writer;
```

</details>

```c++
// Both transfer types
[[nodiscard]] auto make_cancel_handle() const -> cancel_handle;
[[nodiscard]] auto interest() const -> socket_interest;
[[nodiscard]] auto poll() & -> bool;
[[nodiscard]] auto columns() const -> std::size_t;
```

`poll()` returns `false` while pending and `true` when startup or the previous insertion is complete.

The [runnable example](../example/nonblocking_copy/main.cpp) checks its [absolute deadline](Event-Loop.md#notifications-and-deadlines) before each insertion, each attempt to finish writing and each call to `try_get_row()`, even when all data is buffered.

> [!WARNING]
> On expiry, destroying an unfinished transfer closes the connection without a cleanup grace period. In a direct transaction, losing the connection after sending the COPY end marker but before receiving confirmation can leave the write outcome unknown. Check the database before retrying.

Pass the current transaction and [SQL text or a prepared identifier](Statement.md#statement-types). The same [COPY parameter restrictions](Bulk-Transfer.md#copy-and-query-parameters) apply as for the blocking constructors.
`start()` retains the transaction and submits the command immediately. You can release [borrowed statement inputs](Bulk-Transfer.md#transfer-handles-and-input-buffers) as soon as `start()` returns, before the first `poll()`.

Call `poll()` immediately or [await `co_ready()`](#awaiting-copy-operations) to read the initial server response. Once startup succeeds, `columns()` reports the number of columns and the transfer can begin. Calling `columns()` during startup throws `std::logic_error` without interrupting startup.
Whenever a step is pending, follow the [common polling protocol](Event-Loop.md#polling-an-attempt). Use `interest()` to watch for reading and, when requested, writing. Repeat the same step on either event.
Follow the [readiness and rearming rules](Event-Loop.md#readiness-and-event-triggering). After a row, try the next step before sleeping, since libpq may already have the data.
If you yield after a batch, schedule a continuation to resume reading even if no new socket event arrives.
The handles flush and consume input internally. They never wait for socket readiness, use a synchronous timeout or call the configured polling callback.
See [work per turn](#work-per-turn) when sharing the event loop with other operations.

The [read](#reading-without-waiting) and [write](#writing-without-waiting) examples with manual polling use [blocking waits](Event-Loop.md#waiting-in-the-examples) and one absolute `deadline` in libpq microseconds.
Check the deadline before submission and between rows, even when all data is buffered.
In an event loop, register the same interests and your own timer.

On expiry these examples let the exception unwind through the active handle. See [cleanup and recovery](#copy-ownership-and-recovery).

### Work per turn

Nonblocking COPY avoids waiting for socket readiness. Copying, parsing, conversion, allocation and callbacks still run on the calling thread.
`try_get_row()` can parse a large row, and `try_drain()` can discard all available data.
`insert()` serializes a whole row and `insert_raw()` copies the whole input. An insertion or `poll()` can send multiple chunks while the socket stays writable. `try_finish()` can also finish a pending insertion.

Combine row, byte and elapsed-time budgets as needed. A row limit alone cannot bound the duration of a callback.
Checking a budget or deadline between calls cannot interrupt a call already in progress. [Bound individual inputs](Bulk-Transfer.md#bounding-application-memory) where practical.

## Awaiting COPY operations

Include `<tao/pq.hpp>` and `<tao/pq/task.hpp>`. Inside a [taoPQ task](Event-Loop.md#composing-attempts-with-coroutines), keep the handle returned by `start()` and await `co_ready()` before transferring data.
The [examples below](../test/integration/task_copy.cpp) use names from `tao::pq` and an empty table created with `CREATE TEMP TABLE samples (id integer)`.
Run both tasks on the same connection, writing first.

### Writing in a task

Submit each row once. Await `co_ready()` before the next insertion, including after `insert_raw()`.
The writer owns the submitted data while the task is suspended. The server confirms the row count at `co_await writer.co_finish()`, which returns `3` here.

<!-- source: test/integration/task_copy.cpp -->
```c++
auto write_ids( connection& c ) -> task< std::size_t >
{
   auto writer = table_writer::start(
      c.direct(), "COPY samples (id) FROM STDIN" );
   co_await writer.co_ready();

   for( int id = 1; id <= 3; ++id ) {
      writer.insert( id );
      // Resume the insertion without submitting the row again.
      co_await writer.co_ready();
   }
   co_return co_await writer.co_finish();
}
```

### Reading in a task

`sum_ids()` returns `6` after the server confirms completion. A late server error throws at the read that receives it.

<!-- source: test/integration/task_copy.cpp -->
```c++
auto read_id( const nonblocking_table_reader& reader ) -> int
{
   return reader.row().get< int >( 0 );
}

auto sum_ids( connection& c ) -> task< int >
{
   auto reader = table_reader::start(
      c.direct(), "COPY samples (id) TO STDOUT" );
   co_await reader.co_ready();

   int total = 0;
   // The final read checks the server response.
   while( co_await reader.co_get_row() ) {
      total += read_id( reader );
   }
   co_return total;
}
```

The next read or drain invalidates [borrowed data](Bulk-Transfer.md#what-invalidates-borrowed-data) as soon as the step starts, even if it suspends.
Copy any text or raw bytes that you need later. To stop early, use `co_await reader.co_drain()` to discard the remaining data and check the response.

### COPY await expressions

Each method below returns an operation of unspecified type that borrows a non-const lvalue handle. Creating the operation performs no I/O.
Awaiting it tries the step immediately and suspends only when the step needs socket readiness. The task resumes the same step and propagates errors at the await expression.

| Expression | Awaited value | Operation |
|---|---|---|
| `co_await reader.co_ready()` | `void` | Finish [startup](#starting-a-transfer). |
| `co_await reader.co_get_row()` | `bool` | `true` makes `reader.row()` available. `false` confirms completion. |
| `co_await reader.co_get_raw_data()` | `std::string_view` | Borrow a [raw chunk](#reading-without-waiting). An empty view confirms completion. |
| `co_await reader.co_drain()` | `void` | [Discard](#stopping-a-transfer) the remaining data and check completion. |
| `co_await writer.co_ready()` | `void` | Finish startup or resume the previous [insertion](#writing-without-waiting) until the writer can accept another. |
| `co_await writer.co_finish()` | `std::size_t` | Finish any pending insertion and COPY. Return the server's row count, including zero. |
| `co_await writer.co_abort()` | `void` | [Abort](#stopping-a-transfer) before starting `co_finish()` and check the response. |

```c++
// nonblocking_table_reader
[[nodiscard]] auto co_ready() & noexcept;
[[nodiscard]] auto co_get_row() & noexcept;
[[nodiscard]] auto co_get_raw_data() & noexcept;
[[nodiscard]] auto co_drain() & noexcept;

// nonblocking_table_writer
[[nodiscard]] auto co_ready() & noexcept;
[[nodiscard]] auto co_finish() & noexcept;
[[nodiscard]] auto co_abort() & noexcept;
```

**Ownership and recovery.** Keep the handle alive and in place until the await finishes. Only one operation may advance the transfer at a time.
If the task owns an unfinished handle, returning early, abandoning the task or letting an exception escape [closes the connection](#copy-ownership-and-recovery).
If the caller owns the handle, abandoning the task ends the borrow. Resume the pending step or follow the [cleanup rules](#stopping-a-transfer).
Keep any [enclosing transaction](Bulk-Transfer.md#completing-the-transaction) alive and finish it separately. After abort, roll back the transaction or savepoint.

**Fairness.** One `task::poll()` can process the entire transfer while steps keep completing immediately.
Check deadlines between rows. With `poll( tao::pq::stop_on_yield )`, a [task group](Task-Groups.md) or either Asio adapter, [yield explicitly](Event-Loop.md#yielding-to-the-event-loop) after a chosen number of rows or bytes.
With an ordinary `poll()` driver, use [batch tasks](Event-Loop.md#batch-tasks) or manual [read batches](#reading-in-batches) or [write batches](#writing-in-batches).

### Reading COPY in batch tasks

After startup, let each task borrow the reader and update a running total for up to 256 rows.
This example expects one integer column and sums the numbers from 1 to 1,000.

<!-- source: integration/boost_asio_batch/batch.hpp -->
```c++
auto read_batch( tao::pq::nonblocking_table_reader& reader,
                 int& total ) -> tao::pq::task< bool >
{
   for( int i = 0; i < 256; ++i ) {
      if( !co_await reader.co_get_row() ) {
         // Only the final server response confirms success.
         co_return false;
      }
      total += reader.row().as< int >();
   }
   // A full batch needs another read, even at an exact multiple of 256.
   co_return true;
}
```

Keep the reader and total alive until the task finishes. On `true`, schedule another batch as in the [Boost.Asio example](Integrations.md#copy-batches-in-boostasio).
Only use the total as the final answer after `false`. A [late error](Bulk-Transfer.md#checking-the-final-response) can still invalidate a partial sum.

## Reading without waiting

```c++
[[nodiscard]] auto try_get_row() & -> copy_read_status;
[[nodiscard]] auto try_drain() & -> bool;
```

<details class="custom-block details">
<summary>try_get_raw_data(), parse_row(), has_row() and row()</summary>

```c++
[[nodiscard]] auto try_get_raw_data() & -> std::optional<
   std::string_view >;
[[nodiscard]] auto parse_row() & -> bool;
[[nodiscard]] auto has_row() const noexcept -> bool;
[[nodiscard]] auto row() const& -> table_row;
auto row() const&& -> table_row = delete;
```

</details>

Use the [two-row users table](Bulk-Transfer.md#writing-rows) on the same connection. Here `tr` is its current transaction and `process(name, age)` handles one decoded row.

```c++
check_deadline( deadline );
auto reader = tao::pq::table_reader::start(
   tr, "COPY users (name, age) TO STDOUT" );
complete( reader, deadline );

while( true ) {
   check_deadline( deadline );
   const auto status = reader.try_get_row();
   if( status == tao::pq::copy_read_status::done ) {
      break;
   }
   if( status == tao::pq::copy_read_status::pending ) {
      wait_for_socket( reader.interest(), deadline );
      continue;
   }

   const auto [ name, age ] =
      reader.row().as< std::pair< std::string, int > >();
   process( name, age );
}
```

`try_get_row()` returns the `copy_read_status` enum defined in `<tao/pq/copy_read_status.hpp>`. Its underlying type is `std::uint8_t`.
Stream insertion and `std::format` produce `pending`, `row`, `done` or `<unknown>` for an unrecognized value.

Continue through [reader completion](Bulk-Transfer.md#recognizing-reader-completion) to observe [late errors](Bulk-Transfer.md#checking-the-final-response).
Use `row()`, `row().fields()`, `has_row()` and `parse_row()` as with the [synchronous reader](Bulk-Transfer.md#accessing-copy-fields-directly).
`parse_row()` decodes the current buffer without advancing the stream. It returns `false` when no row is buffered, including after a pending read, completion or a drain. Calling it on a moved-from reader throws `std::logic_error`.
Raw reads support CSV and binary COPY. For binary COPY, `try_get_row()` and parsing a buffered chunk with `parse_row()` throw `std::logic_error` without consuming data. Typed reads require the [default text format](Bulk-Transfer.md#copy-format-and-encoding).
Malformed text discards the affected row. A field conversion failure leaves the row available.
Use the [conversion diagnostics](Result-Type-Conversion.md#diagnostic-fields) to inspect the failing field in `reader.row()` before reading or draining again.

**The next read or drain invalidates [borrowed data](Bulk-Transfer.md#what-invalidates-borrowed-data) even if it returns pending.**
Copy the values before handing them to an asynchronous consumer that may outlive the row.
Parsing modifies raw bytes in place. Copy any bytes you need before parsing.

To [stop reading early](#stopping-a-transfer), drain the reader or request cancellation and drain.

### Reading in batches

To share the event loop with other work, limit how many rows a callback processes. The [multiplexed example](../example/multiplexed/main.cpp) reads up to 128 COPY rows per turn so a query on another connection can also make progress.
The example tracks startup with `started`. Once `reader.poll()` succeeds, resume pending reads with `try_get_row()`. Calling `poll()` while waiting for the final COPY response throws `std::logic_error`.

A turn budget gives other callbacks time to run. A [bounded queue](Event-Loop.md#consumer-backpressure) limits how much data the consumer retains. You may need both.

| Why reading stopped | Next step |
|---|---|
| Read returned `pending` | Wait for the requested readiness and repeat the read. |
| Turn budget exhausted | Post a continuation for a later turn. |
| Consumer queue full | Pause reads. Post a continuation when capacity returns. |
| Reader returned `done` | COPY succeeded. No further read is needed. |
| Consumer stopped permanently | Choose [draining, cancellation](#reading-without-waiting) or [abandonment](#copy-ownership-and-recovery). |

The following pseudocode assumes startup has completed. The application retains the reader across callbacks.
As in [pausing a stream](Event-Loop.md#pausing-and-resuming-a-stream), `has_room_or_notify()` checks capacity for the next row and arranges a wakeup if full. If row sizes vary, allow space for a single large row even when limiting the queue by bytes.
Arm a timer as well so the deadline can expire while the socket is quiet. On expiry, remove pending callbacks before [abandoning the reader](#copy-ownership-and-recovery).

```pseudocode
read_batch():
    repeat up to 128 times:
        check_deadline(deadline)
        if not has_room_or_notify(read_batch):
            return
        status = reader.try_get_row()
        if status == pending:
            watch_once(reader.interest(), read_batch)
            return
        if status == done:
            finish()
            return
        process(reader.row())
    post(read_batch)
```

While the queue is full, leave the read watch disarmed and keep the deadline timer active. Resume from [buffered input](Event-Loop.md#buffered-data-and-fairness) without waiting for another socket event.
Copy any borrowed values needed after the next read.

One `try_drain()` call can discard all available data. To limit work per callback, choose incremental discarding **before** starting a drain.
Use the same loop with `try_get_raw_data()` and ignore each nonempty chunk. On `std::nullopt`, wait for the requested readiness. An engaged empty view signals completion.
Keep reading through the final response so that late server errors propagate. Discarding data does not cancel the query.

## Writing without waiting

<details class="custom-block details">
<summary><code>writer.insert(values...) → void</code></summary>

```c++
template< typename... As >
   requires internal::copy_parameters< As... >
void insert( As&&... as ) &;
```

</details>

<details class="custom-block details">
<summary><code>writer.insert_raw(data) → void</code></summary>

```c++
template< text_type T >
void insert_raw( T&& data ) &;
void insert_raw( binary_view data ) &;
```

</details>

```c++
[[nodiscard]] auto try_finish() & -> std::optional< std::size_t >;
[[nodiscard]] auto try_abort() & -> bool;
```

Use the [temporary `users` table](Bulk-Transfer.md#writing-rows) and a current transaction `tr` on the same connection.
Here `users` is a range of records with a text `name` and an integer `age`.
On success, `*count` is the number of rows written by this transfer, including zero for an empty range.
Commit the enclosing database transaction separately to keep the rows.

```c++
check_deadline( deadline );
auto writer = tao::pq::table_writer::start(
   tr, "COPY users (name, age) FROM STDIN" );
complete( writer, deadline );

for( const auto& user : users ) {
   check_deadline( deadline );
   writer.insert( user.name, user.age );
   complete( writer, deadline );
}

std::optional< std::size_t > count;
while( !count ) {
   check_deadline( deadline );
   count = writer.try_finish();
   if( !count ) {
      wait_for_socket( writer.interest(), deadline );
   }
}
```

Submit each insertion **exactly once**. `insert()` serializes a complete row into writer-owned storage.
`insert_raw()` copies the supplied [raw input](Bulk-Transfer.md#writing-raw-data), including any embedded NULs in sized input.
The same [format and width checks](Bulk-Transfer.md#row-types-and-column-counts) apply to typed inserts. Conversion or serialization failure sends none of the row and leaves the writer available.
Both calls attempt immediate transmission. You can [release the input](Bulk-Transfer.md#transfer-handles-and-input-buffers) when the call returns.

The writer retains at most one logical insertion and resumes at the first unsent byte.
The [1 MiB flush limit](Bulk-Transfer.md#what-the-flush-limit-controls) does not bound the size of that insertion.
To limit copying and submission work, feed `insert_raw()` bounded buffers, for example 64 KiB at a time. Buffer boundaries can fall inside fields or rows. Preserve the exact byte sequence of the COPY stream.
For typed `insert()`, the unit of work is a complete row, so consider the size of individual fields too.

Call `poll()` until it returns true before submitting another insertion. Inserting while a write is pending throws `std::logic_error` before the writer validates or copies the new input.
[Pause the producer](#writing-in-batches) while an insertion is pending.
Readiness means the writer can accept the next insertion. Small writes may remain buffered in libpq and PostgreSQL can still reject the data.

* `try_finish()` resumes any pending insertion, queues the end marker once, flushes output and checks the complete response. It returns the validated row count on success. [Commit any enclosing transaction separately](Bulk-Transfer.md#completing-the-transaction).
* `try_abort()` discards unsent application data, requests failure and returns false while pending. It returns true after consuming a `57014` response, even if an independent cancellation reached PostgreSQL first. The same [abort rules](Bulk-Transfer.md#aborting-copy-and-handling-errors) apply to other errors and unexpected success. Roll back an enclosing transaction or savepoint after abort.

Once you start `try_finish()` or `try_abort()`, repeat only that operation until completion. Switching between `try_finish()` and `try_abort()` or inserting more data throws `std::logic_error`.

### Writing in batches

```text
Obtain input → Insert once → Poll
                              ├─ Pending → Wait for readiness → Poll again
                              └─ Ready   → Accept the next insertion
```

| Situation | Next step |
|---|---|
| Startup incomplete | Continue startup with `poll()`. |
| Writer ready and input available | Submit the next insertion once. |
| Insertion pending | Pause the producer. Resume with `poll()` on the requested readiness. |
| Writer ready but producer has no data yet | Wait for input or end of input from the producer. |
| Turn budget exhausted | Post a continuation. |
| All input submitted | Drive `try_finish()` to completion. |
| Need to discard the transfer | Drive `try_abort()` to completion if you have not started `try_finish()`. |

Call `write_batch()` once startup succeeds. Initialize `insertion_pending` to false and retain it with the writer across callbacks.
The application's `take_or_notify()` returns a bounded buffer, signals that input has ended or arranges to post `write_batch()` when input becomes available and returns pending. Coordinate the input check and wakeup registration so new input or end of input cannot be missed.

```pseudocode
write_batch():
    repeat up to the application budget:
        check_deadline(deadline)
        if insertion_pending:
            if not writer.poll():
                watch_once(writer.interest(), write_batch)
                return
            insertion_pending = false

        input = take_or_notify(write_batch)
        if input == pending:
            return
        if input == end:
            finish_copy()
            return

        writer.insert_raw(input)
        insertion_pending = true
    post(write_batch)
```

Here `insertion_pending` means the application still needs to check readiness for the next buffer, even if the insertion completed immediately.
Use the handle's `interest()` for socket watches and keep a deadline timer active during producer and socket waits.
In this example, `finish_copy()` calls `try_finish()` and repeats it on the requested readiness. If you already know a buffer was the last, you can start that phase immediately after submitting it.
Handle [failures and cleanup](#copy-ownership-and-recovery) according to your application's policy.

## Stopping a transfer

First [choose how to stop](Bulk-Transfer.md#choosing-how-to-stop). These workflows assume startup succeeded.
Keep the handle alive and start each cleanup step immediately. On a pending result, watch the operation’s `interest()` and resume that step on readiness.
Keep a [cleanup deadline](Event-Loop.md#execution-and-cleanup-deadlines) active, including time for any rollback.

**Discard unread data.** Stop delivering rows and drive `try_drain()` even if the consumer queue is full. Like synchronous [`drain()`](Bulk-Transfer.md#stopping-a-reader-early), it checks completion without requesting cancellation.

```text
try_drain() → false → Wait for readiness → Repeat try_drain()
            → true  → COPY completed successfully
```

Draining checks the final response and propagates late SQL errors. It allows [data-modifying queries](Bulk-Transfer.md#data-modifying-copy-readers) to complete.
Once draining starts, continue with `try_drain()`. Choose [incremental discarding](#reading-in-batches) beforehand if you need to limit work per turn.

**Abort an import.** Stop the producer. You can start `try_abort()` with an insertion pending, provided you have not started `try_finish()`. The writer discards unsent application data.

```text
try_abort() → false → Wait for readiness → Repeat try_abort()
            → true  → COPY failed and cleanup completed
```

Check the [abort response rules](Bulk-Transfer.md#cancellation-and-abortion) and roll back any failed transaction or savepoint.

**Cancel a reader and recover.** To interrupt a slow query, start [nonblocking dispatch](Cancellation.md#nonblocking-cancellation-dispatch) on demand, even if a drain is already pending.

```c++
auto cancel = reader.make_cancel_handle().cancel_start();
```

```text
Cancellation socket → Poll the dispatch attempt
COPY socket         → Drive try_drain() on the original connection
                    → Resolve both before rollback or reuse
```

Drive both operations concurrently. A successful dispatch cannot tell you whether cancellation took effect.
The drain throws `query_canceled` on `57014` and can succeed if COPY finishes first. If one operation finishes or throws, account for the other before issuing any new command.
[Discard the connection](Cancellation.md#recovering-the-connection) if a late cancellation could still reach it or cleanup cannot finish within budget.

**Interrupt a blocked writer.** For example, if `try_finish()` is waiting for a trigger, use `writer.make_cancel_handle().cancel_start()` and drive dispatch alongside `try_finish()`.
Once finishing has started, you cannot switch to `try_abort()`. The [COPY cancellation tests](../test/integration/copy_stream.cpp) exercise both transfer directions.

## COPY ownership and recovery

See [COPY recovery](Bulk-Transfer.md#stopping-early-and-recovering-from-failures) for local failures, transaction state and write outcomes.

<details class="custom-block details">
<summary>Copy, move and destruction of nonblocking COPY handles</summary>

```c++
// nonblocking_table_reader
nonblocking_table_reader( const nonblocking_table_reader& )
   = delete;
nonblocking_table_reader( nonblocking_table_reader&& ) noexcept;
auto operator=( const nonblocking_table_reader& )
   -> nonblocking_table_reader& = delete;
auto operator=( nonblocking_table_reader&& ) noexcept
   -> nonblocking_table_reader&;
~nonblocking_table_reader();
```

```c++
// nonblocking_table_writer
nonblocking_table_writer( const nonblocking_table_writer& )
   = delete;
nonblocking_table_writer( nonblocking_table_writer&& ) noexcept;
auto operator=( const nonblocking_table_writer& )
   -> nonblocking_table_writer& = delete;
auto operator=( nonblocking_table_writer&& ) noexcept
   -> nonblocking_table_writer&;
~nonblocking_table_writer();
```

</details>

While a [coroutine operation](#copy-await-expressions) borrows a handle, keep the handle in place across suspensions.
When polling manually, you can move a handle between calls, even after a step returns pending. Continue the same step on the new handle.
Moving a reader preserves its borrowed views. Overwriting a handle invalidates views into the destination’s previous transfer.
Moving a writer preserves any unsent bytes. Do not resubmit the insertion.

Keep the handle alive and in place throughout each call and while converting a borrowed row or field.
This includes callbacks such as logging, parameter serialization and result conversion. A callback must not move, overwrite or destroy the active handle.
If a callback needs to stop the transfer, record that decision and act on it after the call returns.

During row or field conversion, you may inspect the current row and perform nested conversions.
You must not poll, read, parse, drain or otherwise modify the reader until the conversion returns or unwinds.
The conversion borrows the row buffer. Violations can invalidate its input without an exception.

The handle retains exclusive access to the connection, including any pool checkout, until completion.
Competing commands, manual socket I/O and pipeline operations throw `std::logic_error`.
Calling a transfer operation recursively from another transfer operation also throws `std::logic_error`.
Keep an explicit transaction alive and finish it separately. If transfer completion releases its [last owner](Transaction.md#mixing-synchronous-and-nonblocking-operations), taoPQ closes the connection to avoid a blocking rollback.
After completion, [check the transaction before reuse](Bulk-Transfer.md#connection-reuse-and-retry-decisions). Polling, reading, writing or finishing again throws `std::logic_error`.

* Invalid statement text, invalid transaction order and pipeline mode cause rejection before submission and leave existing work alone.
* For an empty query or a successful command that does not start COPY, `poll()` consumes the response and releases the transfer before throwing `tao::pq::error`.
* A fully consumed SQL error preserves its diagnostics. An explicit transaction may require rollback. The [final command tag and late error rules](Bulk-Transfer.md#checking-the-final-response) apply in both directions.
* A direction mismatch closes the connection.
* A transport failure or incomplete protocol response closes the connection. A hard deadline can be enforced with `connection::close()`. Check the outcome before repeating a write in autocommit mode.
* Destroying or overwriting an unfinished handle closes the connection immediately, including during startup. The destructor never waits, sends cancellation, drains rows or attempts an abort. Use explicit draining or abortion to preserve the session.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
