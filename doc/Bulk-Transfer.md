# Bulk Transfer

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use PostgreSQL COPY to [write rows](#writing-rows) or [read rows](#reading-rows) in bulk.
These calls can block. For event loops, use [Nonblocking COPY](Nonblocking-COPY.md).

[Choose a strategy](#choosing-a-bulk-transfer-strategy) · [Transfer lifecycle](#transfer-lifecycle) · [Write rows](#writing-rows) · [Read rows](#reading-rows) · [Ownership](#ownership-and-lifetimes) · [Buffering](#memory-consumption-and-buffering) · [Start](#starting-a-transfer) · [Finish](#finishing-a-transfer) · [Recover](#stopping-early-and-recovering-from-failures) · [Synopsis](#synopsis)

## Choosing a bulk transfer strategy

Use COPY when you can process a sequence of rows as one transfer. Choose ordinary SQL when you need to make decisions between rows or bind parameters to a query.

### Writing data

| What you need | Where to start |
|---|---|
| Insert one or a few rows | [Parameterized `INSERT`](Statement.md#positional-parameters) |
| Insert a batch with SQL expressions | [Multi-row `INSERT`](Statement.md#inserting-several-rows) |
| Update existing rows or handle conflicts | `UPDATE`, [`INSERT … ON CONFLICT`](Getting-Started.md#ignoring-a-duplicate) or [`MERGE`➚](https://www.postgresql.org/docs/17/sql-merge.html) where supported |
| Obtain generated values | [`INSERT … RETURNING`](Result.md#reading-a-generated-id) |
| Repeat a statement with different values | [Prepared statement](Prepared-Statements.md#executing-by-name) |
| Reduce waits between separate commands | [Pipeline mode](Pipeline.md#choosing-pipeline-mode), optionally with prepared statements |
| Load structured rows as they arrive | [`table_writer::insert()`](#writing-rows) |
| Load data already encoded for COPY | [`table_writer::insert_raw()`](#writing-raw-data) |
| Validate or transform an import with SQL | [COPY into a staging table](#using-a-staging-table) |

A multi-row `INSERT` is convenient when the batch is already in memory. `COPY FROM STDIN` lets you supply rows incrementally without building a large statement or parameter list.
Values passed to `writer.insert()` do not count toward the [statement parameter limit](Statement.md#parameter-limits).

**COPY or a pipeline?** COPY has one final outcome for the transfer. A pipeline returns results for individual commands and uses [synchronization points](Pipeline.md#transactions-and-synchronization) for error recovery.
Neither runs multiple commands in parallel on one connection. Leave pipeline mode before starting COPY and finish COPY before issuing other commands on that connection.

For application-controlled retries of individual rows, use separate statements. Within a transaction, use [savepoints](Transaction.md#using-savepoints) to isolate expected errors.
Server options vary by version. For example, PostgreSQL 17 supports [`ON_ERROR ignore`➚](https://www.postgresql.org/docs/17/sql-copy.html) to skip rows with input conversion errors in text or CSV imports. This does not cover constraint violations.

### Using a staging table

When you need SQL processing after loading the data, use the same connection throughout. Wrap the steps in an explicit transaction if the import and destination changes must commit together.

```text
Create a temporary staging table
  → COPY rows into it and finish COPY
  → Validate, deduplicate or join the rows with existing data
  → Insert or update destination rows, optionally with RETURNING
```

`COPY FROM` has no `RETURNING` clause. A subsequent `INSERT … SELECT … RETURNING` can give you the generated values.
Staging costs extra storage and processing. To inspect invalid values before converting them, stage selected columns as text. The input must still have valid COPY framing and encoding.

### Reading data

| What you need | Where to start |
|---|---|
| Retrieve an ordinary result | [`execute()`](Statement.md#execute) |
| Retrieve a known subset or stop after a few rows | SQL filtering and [`LIMIT`➚](https://www.postgresql.org/docs/current/queries-limit.html) |
| Process a large result incrementally | [Chunk mode](Transaction.md#streaming-query-results) |
| Process individual rows as they arrive | [Single-row mode](Transaction.md#streaming-query-results) |
| Fetch the next batch on demand | [Cursor](Transaction.md#postgresql-cursors) |
| Filter a large result with bound parameters | [Parameterized streaming query](#copy-and-query-parameters) |
| Export structured rows sequentially | [Typed `table_reader` iteration](#typed-copy-iteration) |
| Export CSV or binary COPY data | [`table_reader::get_raw_data()`](#accessing-copy-fields-directly) |

For large reads, prefer [streaming queries](Performance.md#retrieval) when you need ordinary result handling, adjustable chunk sizes or bound parameters. PostgreSQL rejects placeholders even inside `COPY (SELECT …) TO STDOUT`.
COPY is particularly useful when the destination accepts the encoded data directly. Typed access requires the [default text format](#copy-format-and-encoding).

`COPY TO STDOUT` can also export the results of a [data-modifying query with `RETURNING`➚](https://www.postgresql.org/docs/17/sql-copy.html). Such a query can change the database [even if you stop reading early](#data-modifying-copy-readers).

### Choosing blocking or nonblocking COPY

Both APIs transfer data incrementally. Choose who handles socket waits.

| Application | Starting point |
|---|---|
| Command-line tool or dedicated database worker | [Synchronous reader and writer](../example/bulk_transfer/main.cpp) |
| Event loop, producer or consumer that must yield during socket waits | [Nonblocking COPY](Nonblocking-COPY.md) and its [runnable example](../example/nonblocking_copy/main.cpp) |
| Several transfers on one thread | Separate connections with [multiplexed polling](../example/multiplexed/main.cpp) |

Nonblocking COPY still converts data on the calling thread. It does not guarantee lower memory use or higher throughput. [Compare strategies with your workload](Performance.md#bulk-transfer).

## Transfer lifecycle

COPY reserves the connection until the transfer finishes. [Keep your own handle](Transaction.md#ownership-during-other-operations) to the enclosing transaction. On completion, the reader or writer releases its transaction guard even if the handle remains in scope.

| Milestone | What you know |
|---|---|
| You supplied or received the last row | PostgreSQL can still report an error. |
| COPY completed successfully | taoPQ consumed and validated the [final response](#checking-the-final-response). |
| The database transaction committed | You can no longer roll back the changes. In autocommit mode successful COPY completion includes this step. |

The synchronous constructors wait for the startup response. Nonblocking `start()` submits the command. Call `poll()` until it returns `true` before transferring data.

| Operation | Synchronous | [Nonblocking](Nonblocking-COPY.md#operations) |
|---|---|---|
| [Start reading](#starting-a-transfer) | `table_reader(...)` | `table_reader::start()` then `poll()` |
| [Read a typed row](#reading-the-next-row) | `get_row()` | `try_get_row()` |
| [Read raw data](#accessing-copy-fields-directly) | `get_raw_data()` | `try_get_raw_data()` |
| Discard remaining data | [`drain()`](#stopping-a-reader-early) | [`try_drain()`](Nonblocking-COPY.md#reading-without-waiting) |
| [Request cancellation](#stopping-a-reader-early) | `cancel()` | [Cancellation handle and drain](Nonblocking-COPY.md#stopping-a-transfer) |
| [Start writing](#starting-a-transfer) | `table_writer(...)` | `table_writer::start()` then `poll()` |
| [Submit a row](#writing-rows) | `insert()` | `insert()` then `poll()` |
| [Submit encoded data](#writing-raw-data) | `insert_raw()` | `insert_raw()` then `poll()` |
| [Finish writing](#checking-the-final-response) | `commit()` | `try_commit()` |
| [Abort writing](#aborting-copy-and-handling-errors) | `abort()` | `try_abort()` |

### Recognizing reader completion

```text
Start COPY TO STDOUT → Receive startup response
    → Read zero or more rows → Check final response → COPY complete
```

**Read through the end or drain the reader even if you know the expected row count.** The last row can precede a server error. Even an empty transfer requires a completion check. Use these signals on an active reader, before cancellation or cleanup.

| Reading API | Successful completion |
|---|---|
| [Iteration](#typed-copy-iteration) | The reader's iterator reaches its end. |
| `get_row()` | Returns `false`. |
| `get_raw_data()` | Returns an empty view. |
| `drain()` | Returns normally after checking the final response. |
| `try_get_row()` | Returns `copy_read_status::done`. |
| `try_get_raw_data()` | Returns an engaged optional containing an empty view. |
| `try_drain()` | Returns `true`. |

### Recognizing writer completion

```text
Start COPY FROM STDIN → Receive startup response
    → Submit zero or more insertions → Send COPY end marker
    → Check final response → COPY complete
```

| Observation | Meaning |
|---|---|
| Synchronous `insert()` or `insert_raw()` returns | The writer submitted the data to libpq. |
| Nonblocking `insert()` or `insert_raw()` returns | The writer accepted the data and may still hold unsent bytes. |
| Writer `poll()` returns `true` | You can submit another insertion. PostgreSQL can still reject the data. |
| `commit()` returns or `try_commit()` returns an engaged optional | COPY succeeded. The returned count comes from PostgreSQL. Zero is valid. |

Submit each nonblocking insertion once. [Poll before the next insertion](Nonblocking-COPY.md#writing-without-waiting). If it was the last one, `try_commit()` can finish sending it.

### Completing the transaction

In the [writing example](#writing-rows), `writer.commit()` finishes COPY and [`tr->commit()`](Transaction.md#top-level-commit-outcomes) commits the database transaction.
The same transaction rules apply when a reader exports the results of a data-modifying query.

| Context | After successful COPY |
|---|---|
| [Direct transaction](Transaction.md#direct-transactions) in autocommit mode | The implicit transaction has committed. |
| Explicit database transaction, including one [started manually](Transaction.md#manual-transaction-handling) | Commit or roll back separately. Deferred constraints can still fail at commit. |
| [Savepoint](Transaction.md#releasing-a-savepoint) | Release or roll back the savepoint, then finish the enclosing transaction. |

### Leaving a transfer unfinished

Breaking out of a loop does not finish COPY. A live reader keeps the connection reserved until you [finish or cancel](#stopping-a-reader-early) the transfer or destroy the reader.

| Unfinished transfer | Destructor behavior |
|---|---|
| Synchronous reader | Attempts to drain the remaining data and can block. |
| Synchronous writer | Attempts to [abort COPY](#aborting-copy-and-handling-errors) and can block. |
| Nonblocking reader or writer | [Closes the connection](Nonblocking-COPY.md#copy-ownership-and-recovery) without waiting. |

> [!WARNING]
> Finish the transfer explicitly when its outcome matters. Destructors cannot propagate cleanup errors to the caller.

## Writing Rows

Start with an [idle connection](Connection.md#creating-a-connection) named `connection` and permission to create temporary tables.
The [runnable example](../example/bulk_transfer/main.cpp) creates a temporary `users` table and writes two rows in PostgreSQL's [default text format](#copy-format-and-encoding).

> [!WARNING]
> `writer.commit()` finishes COPY. Call `tr->commit()` separately to keep the changes.
> Without that second commit, the transaction in this example rolls back on scope exit.

<!-- source: example/bulk_transfer/main.cpp -->
```c++
const auto tr = connection->transaction();
tr->execute(
   "CREATE TEMP TABLE users "
   "(name text NOT NULL, age int NOT NULL)" );

tao::pq::table_writer writer(
   tr, "COPY users (name, age) FROM STDIN" );
writer.insert( "Morgan", 42 );
writer.insert( "Tom", 41 );

// Finish COPY before committing the enclosing transaction.
const auto rows_written = writer.commit();
tr->commit();
```

Here `rows_written` is 2. The count comes from PostgreSQL's [`COPY count` command tag](#checking-the-final-response).

Pass each row's values to [`insert()`](#row-types-and-column-counts) in COPY column order. For nullable columns, use `tao::pq::null` for SQL NULL.
Even a small insert can wait for a [buffer flush](#buffering-and-flushes).
Use [`insert_raw()`](#writing-raw-data) for preformatted data.

An unexpected tag or a count that does not fit in `std::size_t` throws `tao::pq::result_error`.
The writer is finished and the server may already have applied the rows. Check the outcome before retrying.
If a write fails, [check whether the writer remains usable](#recovering-a-writer).

## Reading Rows

On the same connection, use `tao::pq::table_reader` to read the two rows back.
[`reader.iter<Ts...>()`](#typed-copy-iteration) converts each row in COPY column order. Let the loop run to the end to [finish the transfer](#finishing-a-transfer).

<!-- source: example/bulk_transfer/main.cpp -->
```c++
std::size_t rows_read = 0;
tao::pq::table_reader reader(
   connection->direct(),
   "COPY users (name, age) TO STDOUT" );

for( const auto [ name, age ] :
     reader.iter< std::string, int >() ) {
   ++rows_read;
   std::cout << name << ' ' << age << '\n';
}
```

The loop prints `Morgan 42` and `Tom 41` in either order. Here `std::string` owns the name.
For borrowed text, [copy what you need](#keeping-data-across-reads) before advancing.

For explicit control over each read, use [`get_row()`](#reading-the-next-row).
To keep all remaining rows, [collect them in a container](#collecting-rows). For binary COPY, [read raw chunks](#reading-binary-copy-data).

If the reader detects a malformed row, such as an invalid escape or an unexpected column count, `get_row()` throws [`tao::pq::result_error`](Error-Handling.md#result-errors).
Iteration and container conversion propagate the exception. See [recovering from read errors](#recovering-from-read-errors) for the reader state after a failure.

## Ownership and lifetimes

**Copy any data you need to keep before advancing the reader.** Keeping the reader alive preserves the transfer, but the next read replaces the current row.

```text
Reader or writer → Transaction guard → Parent transaction → Connection

Reader → Current buffer
           ├─ Encoded bytes before parsing
           └─ Decoded fields after parsing → Row and field views
```

An active transfer retains the supplied transaction and reserves its connection, including any [pool checkout](Connection-Pool.md#borrowing-connections).
[Completing COPY](#transfer-lifecycle) releases the guard. Keep your own handle to an explicit transaction until you commit or roll it back.
Row and field views do not keep the reader, transaction or connection alive.

### Keeping data across reads

| Value | Storage | Survives the next read? |
|---|---|---|
| `table_row` or a slice | Reader | No |
| `table_field` or field iterator | Reader | No |
| `fields()` span and its field pointers | Reader | No |
| `const char*` or `std::string_view` into a field | Reader | No |
| Raw COPY `std::string_view` | Reader | No |
| Converted numbers and `std::string` | The value itself | Yes |
| Pair, tuple, optional or aggregate | Depends on the contained values | Only if independent of the current row |
| Custom conversion result | Depends on the conversion | References to other objects follow those objects' lifetimes |

For a fresh read of the [users table](#writing-rows), include `<string>`, `<string_view>` and `<vector>` alongside `<tao/pq.hpp>`. The view borrows the name for the current iteration. The vector stores a copy for later use.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY users (name, age) TO STDOUT" );

std::vector< std::string > names;
while( reader.get_row() ) {
   const auto name = reader.row().get< std::string_view >( 0 );
   names.emplace_back( name );
}
```

You can also request an owning string directly with `reader.row().get< std::string >( 0 )`.
A `std::vector< std::string_view >` would retain expired views. Likewise, `std::tuple< int, std::string >` owns its text, while `std::tuple< int, std::string_view >` still borrows it.
Use [self-contained values](Result-Type-Conversion.md#self-contained-and-borrowed-results) when passing data to a task, queue or worker that may outlive the row.

### What invalidates borrowed data?

| Operation | Effect on current data |
|---|---|
| Inspect or copy a row, slice or field, or advance a field iterator | Preserves the data without extending its lifetime. |
| Read another row or raw chunk, including through reader iteration | Previous views expire, even on a nonblocking read that returns pending. |
| Start draining or call the synchronous reader’s `cancel()` | Discards the current data. |
| Destroy or overwrite the owning reader | Views into that transfer expire. |
| Move a nonblocking reader between calls | Views into the transferred buffer remain valid through the new owner. |

A failed field conversion leaves the parsed row available. An operation rejected before it touches the buffer can also leave the data intact. See [reader state after an exception](#recovering-from-read-errors).
[`parse_row()`](#accessing-copy-fields-directly) changes raw bytes in place. Copy the original bytes before parsing if you need both representations. A parsing failure discards the buffer.

**Moving between fields and moving between rows have different effects.** A `table_row` or slice supports random access to the current fields.
Its `std::ranges::borrowed_range` guarantee lets field iterators outlive the row view, but they still depend on the reader's current buffer.
[Reader iterators](#iterating-over-rows-and-fields) share one single-pass stream. [Typed iteration](#typed-copy-iteration) also requires the transform view to outlive its iterators.
taoPQ's [container conversions](#collecting-rows) require self-contained elements. Standard range adaptors and collectors can still store borrowed values.

### Transfer handles and input buffers

Synchronous readers and writers cannot be copied or moved. [Nonblocking handles](Nonblocking-COPY.md#copy-ownership-and-recovery) are move-only.
Move them only between calls, after [callbacks](Callbacks.md#lifetime-during-calls) and conversions return. Moving a writer preserves pending data.

Keep borrowed inputs alive and unchanged throughout the indicated call, including callbacks.

| Input | Required until |
|---|---|
| Statement, prepared identifier and parameters | The constructor or `start()` returns |
| Typed row arguments | `insert()` returns |
| Encoded bytes | `insert_raw()` returns |

Both writers serialize typed rows during `insert()`. The synchronous writer borrows raw input while submitting it. The nonblocking writer copies raw bytes and owns any pending data.

For example, the [nonblocking writer](../example/nonblocking_copy/main.cpp) accepts a temporary string for each integer `i`.

<!-- source: example/nonblocking_copy/main.cpp -->
```c++
writer.insert( i, "sample " + std::to_string( i ) );
```

The temporary can be destroyed at the end of the expression, even if [`poll()`](Nonblocking-COPY.md#writing-without-waiting) still has work to do.

## Memory consumption and buffering

COPY lets you process a large transfer incrementally. A single wide row can still require substantial memory.
Budget for the data held at the same time, limit how far the producer can run ahead of the consumer and, in an event loop, [limit work per turn](Nonblocking-COPY.md#work-per-turn).

### Where data accumulates

```text
Reading
PostgreSQL → Socket buffers → libpq input
    → Current row or raw chunk → Converted values → Consumer queue

Writing
Producer queue → Row values or raw input → Writer storage if needed
    → libpq output → Socket buffers → PostgreSQL
```

Several stages can hold data at once. Converting a large field to `std::string` can retain both the decoded row and a copy of the text.
A nonblocking raw write can temporarily hold the original input, the writer's copy and bytes already queued in libpq.

| Operation | Storage to account for |
|---|---|
| Typed read | One complete COPY row decoded in place, plus field pointers |
| Raw read | The complete chunk returned by libpq |
| Conversion and collection | Any allocations for converted fields and all values retained by the container |
| Typed `insert()`, either writer | A reusable buffer for the entire encoded row |
| Synchronous `insert_raw()` | The caller's [borrowed buffer](#transfer-handles-and-input-buffers) |
| Nonblocking `insert_raw()` | A writer-owned copy of the entire input |
| Pending nonblocking write | The same writer buffer holds one insertion. Transmission resumes at the first unsent byte. |

### What the flush limit controls

Both writers count COPY payload across `insert()` and `insert_raw()` calls and submit at most 1 MiB between required flushes.
The synchronous writer flushes before the next chunk would exceed the limit and can wait for socket readiness.
The nonblocking writer can fill the remaining allowance, attempt a flush and return with work pending. Both writers split large inputs into submissions of at most 1 MiB.

> [!IMPORTANT]
> **The 1 MiB limit is not a memory ceiling.** A row or insertion can be larger. Allow separately for protocol overhead, allocated buffer capacity, conversion storage, application queues and socket buffers.

### Raw reads and writes

For [raw writes](#writing-raw-data), you choose how much input to supply per call. Split the stream even within a field or escape sequence as long as the concatenated bytes form valid COPY data.
This lets you produce a large row in pieces when you already control its encoding.

For raw reads, [`PQgetCopyData()`➚](https://www.postgresql.org/docs/17/libpq-copy.html) supplies complete COPY data rows. You cannot request a smaller read.
Raw access avoids typed decoding, but a large field still has to fit in memory. Slicing a returned view cannot reduce the storage needed to receive it.
For [binary COPY](#reading-binary-copy-data), account for the stream header and trailer as well.

### Bounding application memory

| Situation | What to do |
|---|---|
| Many rows | [Iterate](#typed-copy-iteration) instead of collecting the entire transfer. |
| Large individual fields | Select only needed columns. If a single value is too large, reconsider how you represent it. |
| Large encoded input | Supply bounded buffers to `insert_raw()`. |
| Expensive conversions | Convert only needed fields. Use [borrowed values](#keeping-data-across-reads) when their lifetime is sufficient. |
| Slow consumer | Bound queue length and bytes. [Pause reads](Nonblocking-COPY.md#reading-in-batches) when the queue fills. |
| Fast producer | [Pause production](Nonblocking-COPY.md#writing-in-batches) while the writer has a pending insertion. |
| Concurrent transfers | Budget for each connection, transfer and application queue. |
| Occasional large rows | Allow for reusable buffers retaining capacity after a large insertion. |

For example, 1,000 queued rows averaging 10 KiB each occupy about 9.8 MiB of payload alone, before allocation overhead, reader storage and libpq buffers.
A queue length limit gives little control over memory if row sizes vary widely.

## Synopsis

Here `tr` is a transaction handle and `args...` stands for zero or more query parameters.

[Start a transfer](#starting-a-transfer) with the current transaction and a COPY statement.
Both reader and writer report the COPY width with [`columns()`](#starting-a-transfer).

### Writing with `table_writer`

| Method | Purpose | Important notes |
|---|---|---|
| [`insert()`](#row-types-and-column-counts) | Write one text row | Checks the column count |
| [`commit()`](#checking-the-final-response) | Finish COPY | Returns the row count as `std::size_t` |
| [`abort()`](#aborting-copy-and-handling-errors) | Discard the transfer | Waits for the response |
| [`insert_raw()`](#writing-raw-data) | Send encoded bytes | No row checks |

### Reading with `table_reader`

| Method | Purpose | Important notes |
|---|---|---|
| [`get_row()`](#reading-the-next-row) | Read one text row | `false` at end |
| [`row()`](#row-access-and-bounds) | Access the current row | Borrows the buffer |
| [`begin()`](#iterating-over-rows-and-fields) | Iterate over rows | Fetches the next row |
| [`iter<T>()`](#typed-copy-iteration) | Convert as you read | Single pass |
| [`as_container<C>()`](#collecting-rows) | Collect remaining rows | Requires self-contained elements |
| [`drain()`](#stopping-a-reader-early) | Discard unread data | Checks the final response |
| [`cancel()`](#stopping-a-reader-early) | Request cancellation | Accepts SQLSTATE `57014` |

### Selecting and converting fields

- Select fields with [`at()`, `operator[]` or `slice()`](#row-access-and-bounds).
- Convert a row or slice with [`as<T>()`](#converting-rows-and-slices) or start at a column with [`get<T>()`](#converting-rows-and-slices).
- Inspect a field with [`is_null()`, `size()` or `view()`](#sql-null-and-field-text).

### Low-level access

Read encoded chunks with [`get_raw_data()`](#accessing-copy-fields-directly), including [binary COPY data](#reading-binary-copy-data).
For text COPY, use [`parse_row()`](#accessing-copy-fields-directly) to decode a buffered line, [`has_row()`](#accessing-copy-fields-directly) to check for a parsed row and [`fields()`](#accessing-copy-fields-directly) to borrow its pointers.

## Processing rows

### Iterating over rows and fields

<details class="custom-block details">
<summary><code>reader.begin(), reader.end() → table_reader::const_iterator</code></summary>

```c++
[[nodiscard]] auto begin() & -> const_iterator;
[[nodiscard]] auto end() noexcept -> const_iterator;
[[nodiscard]] auto cbegin() &;
[[nodiscard]] auto cend() noexcept;

// table_reader::const_iterator
using value_type = table_row;
using difference_type = std::ptrdiff_t;
using reference = table_row;
using pointer = internal::arrow_proxy< table_row >;
using iterator_concept = std::input_iterator_tag;
const_iterator() = default;
[[nodiscard]] auto operator*() const -> reference;
[[nodiscard]] auto operator->() const -> pointer;
auto operator++() -> const_iterator&;
void operator++( int );
[[nodiscard]] auto operator==(
   const const_iterator& ) const noexcept -> bool = default;
```

</details>

<details class="custom-block details">
<summary><code>row.begin(), row.end() → table_row::const_iterator</code></summary>

```c++
using value_type = table_field;
using size_type = std::size_t;
using difference_type = std::ptrdiff_t;
using reference = value_type;
using const_reference = value_type;
using const_iterator
   = internal::view_iterator< table_row, value_type >;
using iterator = const_iterator;
using const_reverse_iterator
   = internal::reverse_view_iterator< table_row, value_type >;
using reverse_iterator = const_reverse_iterator;

[[nodiscard]] auto begin() const noexcept -> const_iterator;
[[nodiscard]] auto end() const noexcept -> const_iterator;
[[nodiscard]] auto cbegin() const noexcept;
[[nodiscard]] auto cend() const noexcept;
[[nodiscard]] auto rbegin() const noexcept
   -> const_reverse_iterator;
[[nodiscard]] auto rend() const noexcept
   -> const_reverse_iterator;
[[nodiscard]] auto crbegin() const noexcept;
[[nodiscard]] auto crend() const noexcept;
```

</details>

For fields, `cbegin()` and `cend()` return `const_iterator`. The reverse forms return `const_reverse_iterator`. Iterating within the current row does not fetch another row.

You can also iterate over `table_reader` as a C++23 input range. Its public `const_iterator` reads one row at a time.
Call `begin()` or `cbegin()` on a non-const lvalue reader to fetch the next row. Both `end()` and `cend()` return the end iterator without throwing. Each increment reads another row, and reaching the end completes the transfer.

> [!WARNING]
> A copied view still borrows the current row. [Copy the data you need](#keeping-data-across-reads) before advancing.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY users (name, age) TO STDOUT" );

for( const auto row : reader ) {
   for( const auto field : row ) {
      if( !field.is_null() ) {
         std::cout << field.get() << '\n';
      }
   }
}
```

The reader is single-pass. Iterator copies share the same stream. Postfix increment returns `void` because the previous row's storage is reused.
Read the current row with `*it` or `it->member` before advancing.
See [range adaptors and COPY consumption](#range-adaptors-and-copy-consumption) before limiting a loop with `std::views::take`.

Within the current row, `table_row` is a sized random-access range. Its public `const_iterator` yields `table_field` views by value, with the same indexing and [iteration semantics](Result.md#query-results) as a query row.
Use `row.rbegin()` and `row.rend()` to visit fields from last to first within a row or slice. The reader itself remains forward-only and single-pass.
Advancing a field iterator leaves previously obtained field views unchanged.

Like `row`, `table_row` models `std::ranges::view` and `std::ranges::borrowed_range`.
Each field and field iterator copies the row or slice view, so it survives destruction or reassignment of that view.
The copies still [borrow the current COPY buffer](#what-invalidates-borrowed-data).

### Collecting rows

<details class="custom-block details">
<summary><code>reader.as_container&lt;C&gt;() → C</code></summary>

```c++
template< typename T >
   requires internal::result_container< T, table_row >
[[nodiscard]] auto as_container() -> T;
```

</details>

<details class="custom-block details">
<summary><code>reader.vector&lt;T&gt;() → std::vector&lt;T&gt;</code></summary>

```c++
template< internal::vector_element T, typename... Ts >
   requires internal::result_container< std::vector< T, Ts... >,
                                        table_row >
[[nodiscard]] auto vector() -> std::vector< T, Ts... >;
```

</details>

<details class="custom-block details">
<summary><code>reader.map&lt;K, V&gt;() → std::map&lt;K, V&gt;</code></summary>

```c++
template< internal::container_object K,
          internal::mapped_element V,
          typename... Ts >
   requires internal::result_container< std::map< K, V, Ts... >,
                                        table_row >
[[nodiscard]] auto map() -> std::map< K, V, Ts... >;
```

</details>

Use `reader.as_container<C>()` to collect the remaining rows into a new `C`.
The shortcuts `vector<T, Ts...>()` and `map<K, V, Ts...>()` return `std::vector<T, Ts...>` and `std::map<K, V, Ts...>` respectively.
The optional trailing types are the container's remaining template arguments.

A multimap keeps all the names for each age.

```c++
#include <map>
#include <string>

tao::pq::table_reader reader(
   connection->direct(),
   "COPY users (age, name) TO STDOUT" );

using names_by_age = std::multimap< int, std::string >;

const auto names = reader.as_container< names_by_age >();
```

> [!TIP]
> Use `reader.vector< std::string >()` to collect a single text column.
> To count or inspect bytes without copying the text, use [typed iteration](#typed-copy-iteration) with `std::string_view`.

Both blocking and nonblocking readers use `table_row` and `table_field`. Each [row conversion](Result-Type-Conversion.md#checking-conversion-support) must support `table_row`, including conversions nested inside other types.
The blocking reader's `as_container<C>()`, `vector()` and `map()` use the same [container requirements](Result.md#container-conversions) as ordinary results and additionally require a [self-contained](Result-Type-Conversion.md#self-contained-and-borrowed-results) element type.
For `vector<T>()` this element type is `T`. For `map<K, V>()` it is the entire `std::pair< const K, V >`, including when you provide a custom conversion for the pair.

The compiler rejects `reader.vector< std::string_view >()` because advancing the reader would invalidate the stored views.
Finish using each view from `reader.iter< std::string_view >()` or `row.as< std::string_view >()` before the next read.

### Typed COPY iteration

<details class="custom-block details">
<summary><code>reader.iter&lt;T&gt;() → input view of T</code></summary>

```c++
template< internal::result_type_for< table_row > T >
[[nodiscard]] auto iter() &;
template< internal::result_element T,
          internal::result_element U,
          internal::result_element... Ts >
   requires internal::result_type_for< std::tuple< T, U, Ts... >,
                                       table_row >
[[nodiscard]] auto iter() &;
```

</details>

Use `reader.iter<T>()` on a named, non-const blocking reader to convert each row on demand.
As with [`result::iter()`](Result.md#typed-iteration), `iter<T, U, ...>()` is shorthand for `iter<std::tuple<T, U, ...>>()`.
For example, `reader.iter< const int, std::string_view >()` preserves the const integer and borrows the text from the current COPY row.
The complete type must support [`table_row::as<T>()`](Result-Type-Conversion.md#checking-conversion-support). A single type can consume several columns.

You need permission to create temporary tables. Run this setup once on the same connection as the following examples.

```c++
connection->execute(
   "CREATE TEMP TABLE people "
   "(id integer PRIMARY KEY, name text NOT NULL)" );

connection->execute(
   "INSERT INTO people (id, name) "
   "VALUES ($1, $2), ($3, $4)",
   1, "Ada", 2, "Grace" );
```

Read the two columns in the order expected by `iter()`.

The `std::string_view` below borrows the current row. Finish using it inside the loop.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY people (id, name) TO STDOUT" );

for( const auto [ id, name ] :
     reader.iter< int, std::string_view >() ) {
   std::cout << id << ' ' << name << '\n';
}
```

`iter()` checks the format and column count immediately without reading or converting a row.
During binary COPY, `iter()` throws `std::logic_error` before checking the column count.
A column count mismatch throws `tao::pq::result_error`, even for an empty stream or after completion or cancellation.
Either failure leaves the reader and any current row unchanged.

The returned transform view is a single-pass input range. Keep the reader alive for the view and keep the view alive for its iterators.
A range-based loop keeps the temporary view alive through the loop.

* Each call to `begin()` and each increment fetches the next unread row and can block or throw. All views share the same stream.
* Dereferencing returns exactly what `table_row::as<T>()` returns, including [references and qualifiers](Result.md#custom-conversions-returning-references). Repeated dereferencing repeats conversion.
  If conversion throws, the exception propagates and the parsed row remains available. Inspect it with `reader.row()`, retry conversion or advance. See [recovering from read errors](#recovering-from-read-errors).
* Reaching the end completes COPY. Breaking out of the loop or destroying the view leaves the reader where it is. [Finish the transfer](#finishing-a-transfer) before reusing the connection.

[Borrowed values](#keeping-data-across-reads) inside tuples and custom types also expire on the next read.
Collecting `reader.iter<std::string_view>()` with `std::ranges::to<std::vector>()` leaves expired views.
Use `reader.vector<std::string>()` to retain the strings or `reader.iter<std::string>()` to transform owning values before collection.

## Starting a transfer

<details class="custom-block details">
<summary><code>table_writer(tr, statement, args...) → table_writer</code></summary>

```c++
template< statement_type S, typename... As >
   requires internal::statement_parameters< As... >
table_writer( const std::shared_ptr< transaction >& transaction,
              S&& statement,
              As&&... as );
```

</details>

<details class="custom-block details">
<summary><code>table_reader(tr, statement, args...) → table_reader</code></summary>

```c++
template< statement_type S, typename... As >
   requires internal::statement_parameters< As... >
table_reader( const std::shared_ptr< transaction >& transaction,
              S&& statement,
              As&&... as );
```

</details>

```c++
// table_reader and table_writer
[[nodiscard]] auto columns() const noexcept -> std::size_t;
```

See [leaving a transfer unfinished](#leaving-a-transfer-unfinished) for the effects of destruction and [nonblocking COPY](Nonblocking-COPY.md#starting-a-transfer) for the `start()` factories.

<details class="custom-block details">
<summary>Copy, move and destruction of COPY readers and writers</summary>

```c++
// table_writer
~table_writer();
table_writer( const table_writer& ) = delete;
table_writer( table_writer&& ) = delete;
void operator=( const table_writer& ) = delete;
void operator=( table_writer&& ) = delete;
```

```c++
// table_reader
~table_reader();
table_reader( const table_reader& ) = delete;
table_reader( table_reader&& ) = delete;
void operator=( const table_reader& ) = delete;
void operator=( table_reader&& ) = delete;
```

</details>

Construct `table_writer(tr, statement, args...)` for COPY FROM STDIN or `table_reader(tr, statement, args...)` for COPY TO STDOUT.
Both take `tr` by `const std::shared_ptr<transaction>&` and wait for COPY startup. See [COPY and query parameters](#copy-and-query-parameters) before passing statement arguments.

If a synchronous writer receives COPY TO STDOUT, taoPQ requests cancellation and drains the output before reporting the mismatch.
If a synchronous reader receives COPY FROM STDIN, taoPQ aborts the input and propagates the server error.

The reader and writer are noncopyable and nonmovable. They retain the transaction and own protocol access until completion.
Destruction can block. For an event loop use [`start()`](Nonblocking-COPY.md).
After startup, `columns() const noexcept` returns the number of COPY columns as `std::size_t`.

Pass the current transaction and the COPY statement to the reader or writer. Consume all pending results on its connection before starting COPY.
Keep pipeline mode off until the transfer finishes.

Both constructors accept [SQL text](Statement.md#statement-types) or [prepared identifiers](Statement.md#prepared-statements).
You can release [borrowed statement inputs](#transfer-handles-and-input-buffers) when the constructor returns.
Passing a completed transaction or a parent with an active subtransaction throws `std::logic_error` before sending the COPY statement.

A direct transaction can start COPY on an idle connection or inside a valid manual transaction. A database transaction or savepoint requires an active, uncommitted database transaction without errors.
Both constructors reject an invalid transaction or pipeline state with `std::logic_error` and a closed connection with `tao::pq::connection_error`.
These checks run before converting statement parameters or sending SQL. Pending results remain available to the caller.

### COPY and query parameters

PostgreSQL rejects query parameters in COPY, even inside `COPY (SELECT ...) TO STDOUT`.
The reader and writer accept statement arguments and check the [parameter limit](Statement.md#positional-parameters) locally, before PostgreSQL sees the command.

* To load data, pass values to [`writer.insert()`](#writing-rows). The transferred rows do not count toward the statement parameter limit.
* To filter rows by a runtime value, bind it in a [streaming SELECT](Transaction.md#streaming-query-results).
* If you need COPY output, populate a temporary table with a parameterized query on the same connection, then copy from that table.
  See the [temporary table setup](#typed-copy-iteration).

### COPY format and encoding

Use PostgreSQL's default text format for typed reads and writes. Keep the tab delimiter and the `\N` NULL marker and omit headers.
Omit `ENCODING` so [COPY](https://www.postgresql.org/docs/17/sql-copy.html) uses the [connection's UTF-8 encoding](Requirements.md#text-encoding).

taoPQ processes COPY escapes byte by byte. It does not validate UTF-8 or transcode field values.
For other encodings or formats, use `get_raw_data()` or `insert_raw()` and handle the bytes in your application.
Both the reader and writer detect binary COPY from PostgreSQL's initial response. You can continue with the raw API after a typed read or write is rejected.
The initial response does not distinguish CSV or custom text options from the default text format.

## Finishing a transfer

Before issuing another statement, check [reader completion](#recognizing-reader-completion) or [writer completion](#recognizing-writer-completion).

### Stopping a reader early

```c++
void drain();
void cancel();
```

Use `reader.drain()` when you have enough rows and still need to know whether COPY succeeded.
For example, given a transaction `tr`, keep the first value and check completion before using it.

<!-- source: test/integration/table_reader.cpp -->
```c++
constexpr auto statement = "COPY (VALUES (1), (2)) TO STDOUT";
tao::pq::table_reader reader( tr, statement );
std::optional< int > first;
if( reader.get_row() ) {
   first = reader.row().as< int >();
}
reader.drain();
```

**Draining** discards the remaining text or binary data without parsing it or requesting cancellation. It can block while PostgreSQL finishes the statement.
It [checks the final response](#checking-the-final-response) and propagates server errors, including `tao::pq::query_canceled`.
A [data-modifying COPY query](#data-modifying-copy-readers) can commit in autocommit mode even if you discard every row.

**Cancelling** with `reader.cancel()` asks PostgreSQL to stop producing rows and waits for the final response.

* A normal return can mean COPY [finished successfully](#checking-the-final-response) or PostgreSQL reported `query_canceled` (SQLSTATE `57014`). The reader accepts any `57014`, including a server timeout. Check the [transaction status](Session.md#checking-status) and roll back an aborted transaction or savepoint.
* Other server errors propagate as [SQL exceptions](Error-Handling.md#sql-errors) after the response is consumed.
* Native cancellation failures raise `tao::pq::error`. See [timeouts and deadlines](#timeouts-and-deadlines).

Once either operation starts, it invalidates the current row and borrowed views and releases the transaction guard on return or exception.
If the response cannot be fully consumed, taoPQ closes the connection.
Both calls do nothing on a finished reader. Repeating a call cannot recover an earlier error or confirm success.

**Destruction** of an active reader also attempts to drain and can block. It suppresses exceptions.
A [`table_reader.destructor_cleanup_failed` logging callback](Logging.md#failure-and-cleanup-events) can capture the exception with `std::current_exception()`.

### Timeouts and deadlines

Starting COPY, reading a row, writing a buffer and finishing the transfer each use their own [relative timeout](Connection.md#timeouts).
Set a connection deadline to limit the whole synchronous transfer. Expiry before sending the COPY statement leaves the connection usable.
During COPY, expiry can close the connection even when rows or writes are buffered. Draining, aborting and destructor cleanup observe the same absolute limit.
A blocking cancellation request already in progress cannot be interrupted by this deadline.
The read that reaches the end of the stream keeps its deadline while consuming the final result.
`reader.drain()` uses one deadline for all remaining data and the final response. Separate `get_raw_data()` calls each start a new relative timeout.
Likewise, `writer.commit()` uses one deadline to send the end marker and receive the response.

### Checking the final response

```c++
auto commit() -> std::size_t;
```

Both blocking and nonblocking transfers can fail after all expected rows have passed through the application.

```text
Reader    Read rows 1, 2, 3     → Final read   → SQL error
Writer    Insert rows 1, 2, 3   → Commit COPY  → SQL error
```

A database rollback cannot undo external effects of processing earlier rows. For writes, [check the outcome](Error-Handling.md#transaction-outcomes) before reporting success or retrying.

Successful completion requires PostgreSQL's `COPY count` command tag.
The count must be an unsigned decimal integer that fits in `std::size_t`. `commit()` and a completed `try_commit()` return that count. The reader validates it without comparing it to the number of rows the application read.
An unrelated tag or an invalid count throws `tao::pq::result_error` on the final read, drain or writer commit.
The same check applies to `reader.cancel()` if PostgreSQL completed COPY successfully before cancellation took effect.
Validation takes place after consuming the complete response, so a tag error alone leaves the connection usable.

In autocommit mode, a deferred constraint can fail after PostgreSQL reports the COPY count.
The final read, drain or writer commit then throws the [SQLSTATE exception](Error-Handling.md#sqlstate) with the server's diagnostics.
The transfer is finished and the connection can be reused after the complete error response. In an explicit transaction, deferred checks can instead fail at [transaction commit](Transaction.md#committing-a-transaction).

If taoPQ cannot consume the final COPY response, it closes the connection.
Destroying an active reader or writer during [notification delivery](Notifications.md#using-a-connection-during-notification-delivery) on the same connection also closes it.
The destructor skips the drain or abort and reports the failure through `table_reader.destructor_cleanup_failed` or `table_writer.destructor_cleanup_failed`.

## Stopping early and recovering from failures

**Stopping application processing does not stop PostgreSQL.** Keep the transfer and its parent transaction alive while deciding what to do.

1. Pause the producer or consumer. Save the original exception and [SQL diagnostics](Error-Handling.md#structured-diagnostics).
2. Check whether COPY started and whether the connection is still open. A local rejection before submission leaves no new transfer to clean up. A [final response](#checking-the-final-response) can end COPY even when it reports an error.
3. For an active transfer, check whether you can continue [reading](#recovering-from-read-errors) or [writing](#recovering-a-writer). Otherwise [choose how to stop](#choosing-how-to-stop).
4. Complete cleanup, including any separate cancellation dispatch, before issuing another command. If you cannot complete it safely, close the connection.
5. [Roll back a failed transaction](Error-Handling.md#recovering-a-transaction-or-savepoint) or [recover the savepoint](Transaction.md#savepoint-recovery-decisions). Check [connection reuse and write outcomes](#connection-reuse-and-retry-decisions) separately.

### Choosing how to stop

| Goal | Synchronous | [Nonblocking](Nonblocking-COPY.md#stopping-a-transfer) |
|---|---|---|
| Continue processing after a local error | Resume reading or writing | Resume the appropriate operation |
| Discard unread data and check completion | [`drain()`](#stopping-a-reader-early) | Repeat `try_drain()` until true |
| Ask PostgreSQL to stop producing rows | [`cancel()`](#stopping-a-reader-early) | Dispatch cancellation and drain |
| Keep the input supplied so far | `commit()` | Drive `try_commit()` to completion |
| Discard an unfinished import | [`abort()`](#aborting-copy-and-handling-errors) | Drive `try_abort()` to completion |
| Abandon the session immediately | Close the connection | Close the connection or destroy the unfinished handle |

Finish a partial import only if the submitted data forms a complete, acceptable input stream. Once nonblocking commit or abort begins, continue that operation.
[Destructor behavior](#leaving-a-transfer-unfinished) differs between execution models.

### Data-modifying COPY readers

A reader can receive rows from a statement that writes to the database. For example, given a table `items` with an integer column `id`, the following statement inserts two rows.

```sql
COPY (
   INSERT INTO items (id) VALUES (1), (2)
   RETURNING id
) TO STDOUT
```

Breaking out of iteration leaves a live reader active. Draining the reader, including during synchronous destruction, allows the statement to finish and commit in autocommit mode.
Cancellation can arrive too late. Losing the connection before confirmation can leave the outcome unknown.

> [!WARNING]
> If stopping early must discard transactional changes, start an explicit transaction before COPY. Finish the transfer and roll back the transaction or enclosing savepoint, even if COPY succeeded.
> Rollback cannot undo external effects such as files written or messages sent while processing rows.

### Recovering from read errors

Retrieving a row advances the stream. Decoding parses the received bytes. Conversion uses the decoded fields.
The stage that failed determines what you can still inspect or retry.

| Failure | Reader state and next step |
|---|---|
| Operation rejected before reading | Correct the call and resume if the reader is still active. |
| Typed access to binary COPY (`std::logic_error`) | The stream is unchanged. Continue with [raw reads](#reading-binary-copy-data). |
| Malformed text row (`tao::pq::result_error`) | Decoding discarded the row. Read the next row or stop the transfer. |
| Field conversion ([`tao::pq::conversion_error`](Result-Type-Conversion.md#after-a-conversion-failure)) | The parsed row remains available. Inspect the reported column in `reader.row()` or retry conversion before advancing. |
| Application processing failed | The row was already retrieved. Decide whether to continue or stop. See also [failed collection](#recovering-from-a-failed-collection). |
| Final SQL error | COPY has ended after the complete response. Check transaction state. |
| Invalid final tag or count (`tao::pq::result_error`) | The reader is finished. Check the outcome of any writes. |
| Lost connection or incomplete cleanup | Discard the connection if you cannot complete recovery. |

Local parsing and conversion failures leave COPY active. To skip the remaining rows and check completion, call [`drain()`](#stopping-a-reader-early) after the failed operation unwinds.
If a synchronous reader goes out of scope while an exception propagates, its destructor attempts to drain the stream.
After a successful drain you can continue in the same transaction if you kept its handle. A late server error can abort it even though the original exception continues to propagate.

### Recovering a writer

**Check whether transmission began before repeating an insertion.** A local failure can leave earlier rows pending in an active transfer.

| Failure | Writer state and next step |
|---|---|
| Wrong typed row width or invalid raw argument rejected locally | Correct the input and retry. No data from that call was sent. |
| Typed insertion into binary COPY | Continue with [raw insertion](#writing-raw-data). |
| Parameter conversion or serialization failed | No part of this insertion was sent. The writer remains usable. |
| Synchronous transmission failed | The writer attempts [automatic abort](#conversion-and-transmission-failures) and rethrows the original exception. Do not retry on this writer. |
| Nonblocking transport failure | The transfer is unusable and the connection closes. |
| PostgreSQL rejected the completed import | Inspect [SQL diagnostics](#cleanup-and-server-errors) and roll back any failed transaction or savepoint. |
| Invalid final tag or count | The writer is finished. Establish the write outcome before retrying. |
| Abort failed | Check whether the response was fully consumed and the connection remains open. |

Suppose the first two `insert()` calls succeed and serialization of row 3 throws. You can correct row 3 and submit it again, skip it if appropriate, or abort the import.
Committing now can keep rows 1 and 2. A transmission failure is different because part of the insertion may already have reached libpq.

### Cancellation and abortion

PostgreSQL can report SQLSTATE `57014` for a cancellation request, a statement timeout, a writer's `CopyFail` message or an error raised by server-side code.
The SQLSTATE alone cannot identify the cause.

| Operation receiving `57014` | Behavior |
|---|---|
| Ordinary reader completion, including `drain()`, nonblocking reads and `try_drain()` | Throws `tao::pq::query_canceled` |
| Synchronous `reader.cancel()` | Accepts the response as completed cleanup |
| `writer.commit()` or `writer.try_commit()` | Throws `tao::pq::query_canceled` |
| `writer.abort()` or `writer.try_abort()` | Accepts the response as completed cleanup |

A normal return from `reader.cancel()` can also mean COPY succeeded before cancellation took effect.
A successful abort of an active writer means COPY failed and its response was consumed. Other server errors propagate. Unexpected success during abort raises `tao::pq::result_error`.

### Connection reuse and retry decisions

| Situation | Before reusing the connection |
|---|---|
| Local failure with COPY active | Continue or explicitly finish the transfer. |
| Successful COPY in autocommit mode | You can ordinarily issue another command. |
| Successful COPY inside an explicit transaction | Continue through the current transaction. |
| Complete SQL error in a failed transaction | Roll back the transaction or savepoint. |
| Abort or cancellation completed | Settle any separate cancellation dispatch and check [transaction status](Session.md#checking-status) before continuing. |
| Invalid completion tag after the complete response | The tag error alone does not prevent reuse. |
| Closed connection or cleanup cannot be completed | Discard the connection and obtain another one. |

Keep a [pool checkout](Connection-Pool.md#borrowing-connections) until you have resolved the transfer, cancellation and transaction state.
[Synchronous cleanup](#timeouts-and-deadlines) can block. In an event loop, reserve a [cleanup budget](Event-Loop.md#execution-and-cleanup-deadlines) that includes rollback. Close the connection if you run out of time.

**Connection recovery does not establish whether a retry is safe.** In autocommit mode, losing confirmation after sending the COPY end marker can leave an import's outcome unknown.
[Reconcile uncertain writes](Error-Handling.md#reconciling-an-uncertain-write), including writes by readers, before [retrying](Error-Handling.md#retry-decisions).

## Writing details

### Row types and column counts

<details class="custom-block details">
<summary><code>writer.insert(values...) → void</code></summary>

```c++
template< typename... As >
   requires internal::copy_parameters< As... >
void insert( As&&... as );
```

</details>

Use `writer.insert(values...)` to write one row from one or more values. It returns `void`. You cannot pass a [dynamic parameter list](Statement.md#dynamic-parameters) to `insert()`.

Both writers require each argument to satisfy [`parameter_type_direct`](Parameter-Type-Conversion.md#checking-parameter-support) and support [COPY serialization](Parameter-Type-Conversion.md#array-and-copy-serialization) for every column.
Missing support excludes the call at compile time. See [COPY and query parameters](#copy-and-query-parameters) for the distinction between row data and statement arguments.

`writer.columns()` returns the number of columns PostgreSQL expects for this COPY statement, even after the writer finishes.
`insert()` counts the columns contributed by each argument. For example, `writer.insert( std::tuple( "Morgan", 42 ) )` supplies two columns.
A width mismatch throws `std::invalid_argument`. During binary COPY, any typed insert throws `std::logic_error`.
Both checks precede parameter conversion and serialization. They send no data and leave the writer usable.

Each `insert()` call must supply the entire row. Compiler and standard library limits apply to both arguments and expanded columns.

### Buffering and flushes

Even a small insertion can wait for earlier output to flush. The [1 MiB payload limit](#what-the-flush-limit-controls) applies across insertions.

### Writing raw data

<details class="custom-block details">
<summary><code>writer.insert_raw(data) → void</code></summary>

```c++
template< text_type T >
void insert_raw( T&& data );
void insert_raw( binary_view data );
```

</details>

Use `writer.insert_raw(data)` for data already encoded in the format specified by the COPY command. The text and `binary_view` overloads both return `void`. They send bytes without checking row boundaries or column counts.
For binary COPY, supply the complete stream, including its header and trailer, in one or more calls. You can forward chunks from a [binary COPY reader](#reading-binary-copy-data) on a separate connection.
For a table with zero columns in default text format, use `writer.insert_raw( "\n" )` for each row.

| Argument | Bytes sent |
|---|---|
| `std::string`, `std::string_view`, `tao::pq::binary` or `tao::pq::binary_view` | All bytes, including embedded NULs |
| String literal or `const char[N]` | All bytes before the required final NUL. Earlier NULs are rejected. |
| `char[N]` | Bytes before the first NUL within the array. Unused capacity is ignored. |
| `char*` or `const char*` | Bytes before the first NUL. Supply a valid NUL-terminated string. |

A null character pointer, unterminated array or embedded NUL in a constant array throws `std::invalid_argument` before transmission. The writer remains usable.
A literal `nullptr` is rejected at compile time. Passing an array through a pointer loses its bound.
To send a known number of bytes from a character buffer, pass `std::string_view( data, size )`. For a byte buffer, use `tao::pq::binary_view( data, size )`.
Construct the view explicitly for braced character pointer and length pairs or custom string-like types.

An empty `insert_raw()` call on an active writer sends nothing. To write a row containing one empty text field in the default format, use `writer.insert( "" )` or `writer.insert_raw( "\n" )`.

taoPQ splits large buffers into [smaller submissions](#what-the-flush-limit-controls), so you can pass more than `INT_MAX` bytes to `insert_raw()`.
You can also [split the input yourself](#raw-reads-and-writes).
`insert_raw()` borrows the supplied buffer. Keep it alive and unchanged until the call returns, including during callbacks.

### Aborting COPY and handling errors

```c++
void abort();
```

> [!WARNING]
> After aborting COPY, roll back the enclosing transaction or savepoint before continuing.
> In autocommit mode, [settle any separate cancellation dispatch](Cancellation.md#recovering-the-connection) before reuse.

Call `writer.abort()` (returns `void`) to discard the entire COPY operation and wait for PostgreSQL's response.
A normal return from an active writer means COPY failed and taoPQ consumed the response.
Abort accepts [any `57014`](#cancellation-and-abortion), even if an independent cancellation reached PostgreSQL first.
Other server errors, such as invalid input with SQLSTATE `22P02`, propagate as [SQLSTATE exceptions](Error-Handling.md). An unexpected success response throws `tao::pq::result_error`.

For diagnostics, the `connection.get_result.result` [logging callback](Logging.md#logging) can inspect the final result before the writer checks the SQLSTATE.
Use `PQresultErrorField()` with `PG_DIAG_SQLSTATE` or `PG_DIAG_MESSAGE_PRIMARY` on a non-null error result. The callback borrows the result and its fields. Copy any values you need to keep before returning.
Server messages can vary by locale and version. Avoid using their text to decide what caused a cancellation.

Once abort begins, the writer finishes and releases its transaction guard even if cleanup throws. Calling `abort()` on a finished writer has no effect, including after `commit()`.

#### Conversion and transmission failures

`insert()` first serializes the whole row into the writer's reusable buffer.
If parameter conversion or serialization throws, the writer remains usable because it has sent no part of the row.
The synchronous writer releases this buffer when it starts committing or aborting COPY, even if completion fails.

The writer snapshots the timeout and absolute deadline before row conversion. All chunks, flushes, retries and any automatic abort after a write failure share that deadline.
If sending data throws, the writer attempts to abort COPY, releases its transaction guard and rethrows the original exception.
Further writes and `commit()` on that writer fail with `std::logic_error`. This prevents committing a partially sent buffer.

#### Cleanup and server errors

Destroying an active writer aborts COPY using the current timeout and absolute deadline. If automatic abort fails, taoPQ reports it through [`table_writer.destructor_cleanup_failed`](Logging.md#failure-and-cleanup-events).
Automatic abort also accepts `57014` without reporting a cleanup failure.
Both `commit()` and `try_commit()` report it as `tao::pq::query_canceled`.

If PostgreSQL rejects the data, `commit()` throws and releases the writer's transaction guard. Roll back the enclosing transaction after a failed or aborted COPY before continuing.
A [SQLSTATE exception](Error-Handling.md#structured-diagnostics) from `commit()` can identify the violated constraint in `e.diagnostics.constraint_name` and provide COPY-specific information in `e.diagnostics.context`. Both fields are optional.

### Writer callbacks

Recursive calls to `insert()`, `insert_raw()`, `commit()` or `abort()` on the same writer throw `std::logic_error`.
This applies during parameter conversion, serialization, transmission, commit and both explicit and automatic abort.
`insert()` rejects recursive calls and calls on a finished writer before constructing parameter traits or invoking `to_taopq()`.

During typed insertion, the [connection callback restrictions](Callbacks.md#callback-reentrancy) cover both parameter conversion and serialization into the COPY buffer.
Keep the writer alive throughout each operation. The recursion check provides no synchronization between threads.
The [logging mechanism](Logging.md#logging) suppresses exceptions from logging callbacks. Catch the exception inside the callback if you need to observe it.

## Reading details

### Range adaptors and COPY consumption

Unlike a [query result](Result.md#ranges-and-views), a blocking reader fetches data as you iterate.
An adaptor can read more rows than it yields. Each read can block, throw or invalidate borrowed data.
Collecting `table_row` objects or `std::string_view` values from a transform view leaves you with expired views as the reader advances.
Use owning values when collecting rows.

The next two examples use the [temporary `people` table](#typed-copy-iteration).
With [C++23 `std::ranges::to`](Result.md#collecting-a-view-with-stdrangesto), you can collect values computed from the current row.
Here each string view is used only to count bytes. The vector stores the counts and remains valid after COPY finishes.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY (SELECT name FROM people ORDER BY id) TO STDOUT" );

const auto lengths = reader.iter< std::string_view >()
   | std::views::transform( []( std::string_view name ) {
      return name.size();
   } )
   | std::ranges::to< std::vector >();  // { 3, 5 }
```

To send the values as one array, [`tao::pq::as_array()`](Parameter-Type-Conversion.md#explicit-array-conversion) encodes each view before the next read.
The resulting parameter owns the complete array text. Names such as `"a,b"` and `"NULL"` each remain one string element.
If conversion throws, the reader might be partway through the transfer.
See [finishing a transfer](#finishing-a-transfer) before reusing the connection.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY people (name) TO STDOUT" );

const auto names = tao::pq::as_array(
   reader.iter< std::string_view >() );
const auto rows =
   connection->execute( "SELECT $1::text[]", names );
```

#### Limiting the number of rows

If you need to resume at the next unread row, check the limit before calling `get_row()`.
This example reads two rows and then collects the remaining two.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY (SELECT generate_series(1, 4)) TO STDOUT" );

for( int i = 0; ( i < 2 ) && reader.get_row(); ++i ) {
   std::cout << reader.row().as< int >() << '\n';  // 1, 2
}

const auto rest = reader.vector< int >();          // 3, 4
```

By comparison, a loop over `reader | std::views::take( 2 )` or `reader.iter<int>() | std::views::take( 2 )` fetches the third row on its final increment.
With the same four rows and a fresh reader, the third row is still accessible through `row()`. The next read advances past it.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY (SELECT generate_series(1, 4)) TO STDOUT" );

for( const auto row : reader | std::views::take( 2 ) ) {
   std::cout << row.as< int >() << '\n';           // 1, 2
}

const int current = reader.row().as< int >();     // 3

const auto rest = reader.vector< int >();          // 4
```

Constructing the `take` view alone reads nothing. Calling its `begin()` starts a read even for `take( 0 )`.
For an unknown number of rows, check `has_row()` before accessing `row()`. Starting a new loop calls `begin()` again and fetches the next row.
To limit the transfer itself, put `LIMIT` in the COPY query. If you stop early, follow the [completion and cancellation rules](#finishing-a-transfer).

### Temporary readers

Give the reader a name before borrowing from it. Calls to `get_raw_data()`, `fields()`, `row()`, `iter<T>()`, `begin()` and `cbegin()` require an lvalue reader.
The compiler rejects these calls on a temporary or on `std::move( reader )`. The empty iterators returned by `end()` and `cend()` are independent of the reader.

For example, calling `table_reader( tr, sql ).get_raw_data()` would leave a view into a destroyed buffer.
Keep the reader alive and copy the bytes if you need them after the next read.
The example below retains the entire export in memory. For larger transfers, process each chunk as it arrives.

```c++
tao::pq::table_reader reader(
   tr, "COPY users (name, age) TO STDOUT" );

std::vector< std::string > chunks;

for( auto chunk = reader.get_raw_data();
     !chunk.empty();
     chunk = reader.get_raw_data() ) {
   chunks.emplace_back( chunk );
}
```

You can still collect self-contained values directly from a temporary reader.
A range-based loop also keeps a temporary reader alive until the loop ends. Finish using each borrowed value before advancing.

```c++
const auto names =
   tao::pq::table_reader(
      tr, "COPY users (name) TO STDOUT" )
      .vector< std::string >();

for( const auto row :
     tao::pq::table_reader(
        tr, "COPY users (name) TO STDOUT" ) ) {
   std::cout << row.as< std::string_view >() << '\n';
}
```

### Reading the next row

```c++
[[nodiscard]] auto get_row() -> bool;
[[nodiscard]] auto has_row() const noexcept -> bool;
[[nodiscard]] auto row() & -> table_row;
```

`get_row()` can block. It advances the stream and returns `true` for a decoded text row or `false` after the final response.
`has_row()` checks the current buffer without advancing. `row()` borrows the current row and throws `std::logic_error` if there is none. Finish using the row before advancing, draining, cancelling or destroying the reader.
See [reader state after an exception](#recovering-from-read-errors) before resuming a failed read.

For the [two-column reader](#reading-rows), you can replace the typed loop with this one.

```c++
while( reader.get_row() ) {
   const auto [ name, age ] = reader.row().pair< std::string, int >();
   ++rows_read;
   std::cout << name << ' ' << age << '\n';
}
```

### Row access and bounds

<details class="custom-block details">
<summary><code>row.at(column), row[column] → table_field</code></summary>

```c++
[[nodiscard]] auto at( const std::size_t column ) const
   -> table_field;
[[nodiscard]] auto operator[](
   const std::size_t column ) const noexcept -> table_field;
```

</details>

```c++
[[nodiscard]] auto columns() const noexcept -> std::size_t;
[[nodiscard]] auto slice( const std::size_t offset,
                          const std::size_t in_columns ) const
   -> table_row;
```

Call `row()` on a non-const lvalue reader to borrow the current `table_row`.
Use `row.columns() const noexcept` for its width as a `std::size_t` and `row.slice(offset, count)` for a narrower view.
Both `table_row` and `table_field` are final, copyable views. Access fields by index or iteration, including on rows obtained from a reader iterator.
To add behavior, store a copy of the view as a member. Copying the view borrows the same fields and does not extend their lifetime.

`reader.row()` requires a successfully parsed row. It throws `std::logic_error` before the first row, between a raw read and parsing, after a parsing failure, during binary COPY and after cancellation or completion.
Dereferencing a reader iterator without a current row, including the end iterator, also throws `std::logic_error`.

While the reader is alive and has no parsed row, reading a value through a previously obtained row or field also throws `std::logic_error`.
Once another row has been parsed, the reader cannot distinguish old views from current ones. Always obtain fresh views after advancing.

Column indices start at zero and are relative to the current row or slice. Use `at()` for checked field access. `operator[]` constructs a field view without checking the index.
`at()`, `get()` and `is_null()` throw `std::out_of_range` for invalid columns. A parsed zero-column row is valid and has no accessible fields.
`slice(offset, count)` throws `std::invalid_argument` for a zero count and `std::out_of_range` if the requested columns exceed the current view.
Failed access does not advance the reader or change the buffered data.

### Converting rows and slices

<details class="custom-block details">
<summary><code>row.as&lt;T&gt;(), row.get&lt;T&gt;(column) → T</code></summary>

```c++
template< result_type_direct T >
[[nodiscard]] auto get( const std::size_t column ) const -> T;
template< result_type_composite T >
   requires internal::result_type_for< T, table_row >
[[nodiscard]] auto get( const std::size_t column ) const -> T;
template< internal::result_type_for< table_row > T >
[[nodiscard]] auto as() const -> T;
template< typename T >
   requires( is_aggregate_result< T >
             && internal::result_type_for< T, table_row > )
[[nodiscard]] operator T() const;
```

</details>

<details class="custom-block details">
<summary><code>row.optional&lt;T&gt;(), row.optional&lt;T&gt;(column) → std::optional&lt;T&gt;</code></summary>

```c++
template< internal::optional_result_for< table_row > T >
[[nodiscard]] auto optional( const std::size_t column ) const;
template< internal::optional_result_for< table_row > T >
[[nodiscard]] auto optional() const;
```

</details>

<details class="custom-block details">
<summary><code>row.pair&lt;T, U&gt;() → std::pair&lt;T, U&gt;</code></summary>

```c++
template< internal::result_element T, internal::result_element U >
   requires internal::result_type_for< std::pair< T, U >,
                                       table_row >
[[nodiscard]] auto pair() const;
```

</details>

<details class="custom-block details">
<summary><code>row.tuple&lt;Ts...&gt;() → std::tuple&lt;Ts...&gt;</code></summary>

```c++
template< internal::result_element... Ts >
   requires internal::result_type_for< std::tuple< Ts... >,
                                       table_row >
[[nodiscard]] auto tuple() const;
```

</details>

Choose a [conversion that supports `table_row`](Result-Type-Conversion.md#checking-conversion-support). A query-only conversion does not suffice.

| Call | Columns converted | Result |
|---|---|---|
| `get<T>(j)` | Starting at index `j` | `T` |
| `optional<T>(j)` | Starting at index `j` | `std::optional<T>` |
| `as<T>()` | Entire row or slice | `T` |
| `optional<T>()` | Entire row or slice | `std::optional<T>` |
| `pair<T, U>()` | Entire row or slice | `std::pair<T, U>` |
| `tuple<Ts...>()` | Entire row or slice | `std::tuple<Ts...>` |

A `table_row` converts implicitly to a [registered aggregate](Aggregate-Support.md#direct-result-conversion) when all members support COPY input. Use `as<T>()` for explicit conversion.
See [SQL NULL and field text](#sql-null-and-field-text) for optional conversions.

### SQL NULL and field text

```c++
// table_row
[[nodiscard]] auto is_null( const std::size_t column ) const
   -> bool;
[[nodiscard]] auto get( const std::size_t column ) const -> const
   char*;
```

<details class="custom-block details">
<summary>table_field accessors and comparison with null</summary>

```c++
[[nodiscard]] auto index() const noexcept -> std::size_t;
[[nodiscard]] auto is_null() const -> bool;
[[nodiscard]] auto size() const -> std::size_t;
[[nodiscard]] auto view() const -> std::string_view;
[[nodiscard]] auto get() const -> const char*;
[[nodiscard]] auto operator==( null_t /*unused*/ ) const;
```

</details>

<details class="custom-block details">
<summary><code>field.as&lt;T&gt;() → T</code></summary>

```c++
template< internal::result_type_for< table_row > T >
   requires( result_traits_size< T > == 1 )
[[nodiscard]] auto as() const -> T;
```

</details>

<details class="custom-block details">
<summary><code>field.optional&lt;T&gt;() → std::optional&lt;T&gt;</code></summary>

```c++
template< internal::optional_field_for< table_row > T >
[[nodiscard]] auto optional() const;
```

</details>

`field == tao::pq::null` returns the same `bool` as `field.is_null()`.

`field.index() const noexcept` returns the zero-based index within the row or slice as a `std::size_t`.
Blocking and nonblocking text COPY readers follow the same rules as [ordinary result fields](Result.md#fields).
`row.get(column)` and `field.get()` return a non-null pointer to the decoded, zero-terminated text or throw `tao::pq::conversion_error` for SQL NULL.
[`e.diagnostics.column`](Result-Type-Conversion.md#diagnostic-fields) gives the zero-based column in the full COPY row, even when you access it through a slice.

| Field | `is_null()` | `size()` | `view()` |
|---|---|---|---|
| SQL NULL | `true` | 0 | Throws `conversion_error` |
| Empty text | `false` | 0 | Empty `std::string_view` |
| `ä` in UTF-8 | `false` | 2 | View of `ä` |

`table_field::size()` counts decoded bytes excluding the terminator. For example, an escaped tab occupies one decoded byte.
Both `size()` and `view()` scan the field in linear time without allocating or copying. If you need both the text and its length, call `view()` once and use the returned view's `size()`.
The pointer and view [borrow the current row](#what-invalidates-borrowed-data). Copy the text before advancing.

`field.as<T>()` requires a one-column COPY conversion and returns `T`.
For `field.optional<T>()`, both `T` and `std::optional<T>` must consume one column.
Use `row.optional<T>(column)` or `field.optional<T>()` to receive an empty optional for SQL NULL.
The same [optional result requirements](Result-Type-Conversion.md#optional-result-requirements) apply to query and COPY helpers. The optional conversion must support COPY rows.
Direct conversions to `T` honor a custom [`result_traits<T>::null()`](Result-Type-Conversion.md#direct-and-row-conversions), which must return exactly `T`.
The low-level [`reader.fields()`](#accessing-copy-fields-directly) span represents SQL NULL as `nullptr`.

### Recovering from a failed collection

See [reader recovery](#recovering-from-read-errors) for the current row and [COPY recovery](#stopping-early-and-recovering-from-failures) before reusing the connection.

COPY is forward-only. If `vector()` or another container conversion throws, it destroys the container it was building. Rows already consumed cannot be replayed. A subsequent container conversion starts at the next unread row.
Before constructing the container or reading any data, the reader checks that the container's `value_type` expects exactly the number of columns announced by COPY.
This check applies even to an empty stream and after completion or cancellation.
A mismatch throws `tao::pq::result_error` and leaves the reader unchanged. The current row and its borrowed values remain valid, and you can retry with a matching type without losing any unread rows.

If constructing the container throws, collection has consumed no rows. If converting or inserting an element throws, the parsed row remains available through `row()`.
If you process rows in a loop, any work you completed before the exception remains your responsibility.

### Reader callbacks

During row or field conversion, you must keep the reader alive and must not advance, parse, cancel, drain or otherwise modify it.
This includes advancing an iterator from a custom conversion. Replacing the row buffer can invalidate data still in use.
You may inspect the current row and perform nested conversions, including conversions of other columns.
If conversion throws, you can inspect the same row, retry the conversion, advance, drain or cancel once the outer operation has unwound.

When converting a row or field directly or dereferencing a typed iterator, do not rely on an exception to prevent recursive reader use.
While the reader is reading, parsing, collecting, cancelling or draining COPY, recursive calls to `get_raw_data()`, `parse_row()`, `get_row()`, `drain()` or `cancel()` throw `std::logic_error` before changing its state.
The same applies to `begin()`, `cbegin()`, advancing a reader iterator and starting another container conversion.
For `as_container()`, `vector()` and `map()`, this check covers container construction, element conversion, insertion and cleanup during exception handling.

You can still inspect `columns()`, `has_row()` and `fields()`. A row being read becomes available only after parsing succeeds.

The [logging mechanism](Logging.md#logging) suppresses uncaught exceptions from logging callbacks, so the outer operation continues.
An exception escaping a custom polling callback propagates to the caller during a read. The reader releases its reentrancy guard even when an exception escapes.
Keep the reader [alive throughout each call](Callbacks.md#lifetime-during-calls). The guard does not synchronize threads.

### Accessing COPY fields directly

<details class="custom-block details">
<summary>get_raw_data(), parse_row() and fields() on table_reader</summary>

```c++
[[nodiscard]] auto get_raw_data() & -> std::string_view;
[[nodiscard]] auto parse_row() -> bool;
[[nodiscard]] auto fields() const& noexcept
   -> std::span< const char* const >;
auto fields() const&& -> std::span< const char* const > = delete;
```

</details>

The public `table_reader` interface provides three ways to read COPY data.

| Access | Operation | Result |
|---|---|---|
| Encoded bytes | `get_raw_data()` | Advances and borrows the next chunk as a `std::string_view` |
| Decoded fields | `fields()` | Borrows the current row's field pointers as a `std::span< const char* const >` |
| Typed values | `row()` | Returns a borrowed `table_row` for conversion with `get<T>()` or `as<T>()` |

Call `get_raw_data()` and `row()` on a non-const lvalue reader. `fields() const& noexcept` also accepts const lvalues. None of these views can be obtained from a temporary reader.
`has_row() const noexcept` reports whether a parsed row is available.

Use `get_row()` to advance and decode in one call, or `parse_row()` to decode a text line already read with `get_raw_data()`.

For text COPY the reader owns one pointer slot per column and reuses those slots for every row. After a successful `get_row()`, the span borrows those slots and each non-null pointer borrows bytes from the reader's buffer. SQL `NULL` is represented by `nullptr`. An empty string has a non-null pointer to a terminating zero.

```c++
while( reader.get_row() ) {
   for( const char* field : reader.fields() ) {
      std::cout << ( field ? field : "NULL" ) << '\n';
   }
}
```

For separate reading and parsing, `get_raw_data()` advances the stream and returns a borrowed view of the encoded COPY line, including its final newline. An empty view indicates the end of the stream.
Calling `get_raw_data()` or `get_row()` again advances past that line even if you have yet to parse it.
To decode the buffered line, call `parse_row()`. It modifies the buffer in place without allocating on success. Copy the original bytes first if you need to keep them.
The view expires on the next read, draining, cancellation, destruction of the reader or a parsing failure.

```c++
while( true ) {
   const auto line = reader.get_raw_data();
   if( line.empty() ) {
      break;
   }
   const std::string original( line );
   if( reader.parse_row() ) {
      process( original, reader.fields() );
   }
}
```

`parse_row()` returns `true` for a successfully decoded row, including on repeated calls. It returns `false` when there is no buffered row, including after completion, draining or cancellation.
On malformed input it throws `tao::pq::result_error` and discards the failed row. Then `has_row()` is false, `fields()` is empty and another `parse_row()` returns `false`.
Only call `row()` when `has_row()` is true.

The span is empty before parsing, after cancellation and at the end of the transfer. Use `has_row()` to distinguish a parsed zero-column row from an unavailable row. Obtain a fresh span for each row. Copy any field values you need before the next read, draining, cancellation or destruction of the reader.

### Reading binary COPY data

The reader detects `FORMAT binary` from PostgreSQL's initial COPY response. Use `get_raw_data()` to read the complete stream, including its binary header and trailer.
Each nonempty view borrows a chunk of bytes that can contain embedded NULs. Use its size and consume or copy the bytes before the next read, draining, cancellation or destruction of the reader.

```c++
tao::pq::table_reader reader(
   tr, "COPY users TO STDOUT WITH (FORMAT binary)" );

for( auto chunk = reader.get_raw_data();
     !chunk.empty();
     chunk = reader.get_raw_data() ) {
   process_bytes( chunk );
}
```

During binary COPY, `get_row()`, iteration and container conversion throw `std::logic_error` before fetching data.
Calling `parse_row()` on a buffered binary chunk throws the same exception and leaves the view and its bytes intact.
With no buffered data, `parse_row()` still returns `false`. You can continue reading raw bytes after a rejected typed operation.
`has_row()` remains false and `fields()` stays empty because both describe decoded fields.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
