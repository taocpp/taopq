# Bulk Transfer

Use `tao::pq::table_writer` to send rows with `COPY FROM STDIN` and `tao::pq::table_reader` to receive rows with `COPY TO STDOUT`.

For iteration, see [typed COPY iteration](#typed-copy-iteration) and [range adaptors and COPY consumption](#range-adaptors-and-copy-consumption). For event loops, see [Nonblocking COPY](#nonblocking-copy).

Both constructors accept [SQL text](Statement.md#statement-types) or [prepared identifiers](Statement.md#prepared-statements) and require the current transaction.
You can release the statement buffer as soon as the constructor returns, even if the transfer is still in progress.
Passing a completed transaction or a parent with an active subtransaction throws `std::logic_error` before sending the COPY statement.

Start COPY with pipeline mode off and all pending results consumed. A direct transaction can start COPY on an idle connection or inside a valid manual transaction. A database transaction or savepoint requires an active, uncommitted database transaction without errors.
Both constructors reject an invalid transaction or pipeline state with `std::logic_error` and a closed connection with `tao::pq::connection_error`.
These checks run before converting statement parameters or sending SQL. Pending results remain available to the caller.

The [statement parameter limit](Statement.md#positional-parameters) applies to arguments bound to the COPY command. Rows transferred by COPY do not count toward this limit.

## COPY format and encoding

Use PostgreSQL's default text format and UTF-8 for typed reads and writes. Keep the tab delimiter and the `\N` NULL marker and omit headers.
The [COPY command](https://www.postgresql.org/docs/17/sql-copy.html) defaults to the [connection's UTF-8 encoding](Requirements.md#text-encoding).
Omit the `ENCODING` option for typed transfers.

taoPQ processes COPY escapes byte by byte. It does not validate UTF-8 or transcode field values.
For other encodings or formats, use `get_raw_data()` or `insert_raw()` and handle the bytes in your application.
Both the reader and writer detect binary COPY from PostgreSQL's initial response. That response does not distinguish CSV or custom text options from the default text format.

## Writing Rows

Pass the current transaction and the COPY statement to the writer. Each call to `insert()` serializes one row in the COPY column order. Pass one or more values directly to `insert()`. Dynamic `tao::pq::parameter< Max >` objects are unsupported. Use `tao::pq::null` for SQL `NULL`.

Both writers require each argument to satisfy [`parameter_type_direct`](Parameter-Type-Conversion.md#parameter-type-conversion) and support [COPY serialization](Parameter-Type-Conversion.md#array-and-copy-serialization) for every column.
Missing support excludes the call at compile time. Parameters passed to the COPY statement itself follow the [SQL parameter rules](Parameter-Type-Conversion.md#parameter-type-conversion).

```c++
auto tr = connection->transaction();
tao::pq::table_writer writer( tr, "COPY users ( name, age ) FROM STDIN" );
writer.insert( "Daniel", 42 );
writer.insert( "Tom", 41 );
const auto rows_written = writer.commit();
tr->commit();
```

`writer.columns()` returns the number of columns PostgreSQL expects for this COPY statement, even after the writer finishes.
`insert()` counts the columns contributed by each argument. For example, `writer.insert( std::tuple( "Daniel", 42 ) )` supplies two columns.
A width mismatch throws `std::invalid_argument`. During binary COPY, any typed insert throws `std::logic_error`.
Both checks precede parameter conversion and serialization. They send no data and leave the writer usable.

For very wide rows, compiler and standard library limits can affect how many arguments you can pass to `insert()` on either writer.
Each call must supply the entire row.

`writer.commit()` finishes COPY and returns the row count from PostgreSQL's `COPY count` command tag. If you opened an explicit database transaction, commit it separately to keep the changes.
An unexpected command tag or a count that cannot be represented as `std::size_t` throws `tao::pq::result_error`. The writer is finished and the server may already have applied the rows. Check the outcome before retrying.

### Writing raw data

Use `insert_raw()` for data already encoded in the format specified by the COPY command. It sends bytes without checking row boundaries or column counts.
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
When migrating from the former `std::string_view` overload, construct the view explicitly for braced character pointer and length pairs or custom string-like types.

An empty `insert_raw()` call on an active writer sends nothing. To write a row containing one empty text field in the default format, use `writer.insert( "" )` or `writer.insert_raw( "\n" )`.

taoPQ sends large buffers in chunks of at most 1 MiB. You can pass a buffer larger than `INT_MAX` bytes to `insert_raw()` without splitting it yourself.
Chunks can span rows or split a field or escape sequence.
`insert_raw()` borrows the supplied buffer. Keep it alive and unchanged until the call returns, including during callbacks.

### Aborting COPY and handling errors

Call `writer.abort()` to discard the entire COPY operation and wait for PostgreSQL's response.
A normal return from an active writer means COPY failed and taoPQ consumed the response.
PostgreSQL reports the writer's `CopyFail` message as SQLSTATE `57014` (`query_canceled`). An independent cancellation, a server-side `statement_timeout` or a trigger can produce the same SQLSTATE first.
The writer accepts any `57014` during abort, so a normal return cannot tell you what caused the cancellation.
Other server errors, such as invalid input with SQLSTATE `22P02`, propagate as [SQLSTATE exceptions](Error-Handling.md). An unexpected success response throws `tao::pq::result_error`.

For diagnostics, the `connection.get_result.result` [logging callback](Connection.md#logging) can inspect the final result before the writer checks the SQLSTATE.
Use `PQresultErrorField()` with `PG_DIAG_SQLSTATE` or `PG_DIAG_MESSAGE_PRIMARY` on a non-null error result. The callback borrows the result and its fields. Copy any values you need to keep before returning.
Server messages can vary by locale and version. Avoid using their text to decide what caused a cancellation.

Once abort begins, the writer finishes and releases its transaction guard even if cleanup throws. Calling `abort()` on a finished writer has no effect, including after `commit()`.
An explicit transaction or savepoint needs a rollback after abort. In autocommit mode you can reuse the connection once the response is consumed.

`insert()` first serializes the whole row into the writer's reusable buffer.
If parameter conversion or serialization throws, the writer remains usable because it has sent no part of the row.
The writer snapshots the timeout and absolute deadline before row conversion. All chunks, retries and any automatic abort after a write failure share that deadline.
If sending data throws, the writer attempts to abort COPY, releases its transaction guard and rethrows the original exception.
Further writes and `commit()` on that writer fail with `std::logic_error`. This prevents committing a partially sent buffer.

Destroying an active writer aborts COPY using the current timeout and absolute deadline. If automatic abort fails, taoPQ reports it through [`table_writer.destructor_cleanup_failed`](Connection.md#failure-and-cleanup-events).
Automatic abort also accepts `57014` without reporting a cleanup failure.
Both `commit()` and `try_commit()` report it as `tao::pq::query_canceled`.
If PostgreSQL rejects the data, `commit()` throws and releases the writer's transaction guard. Roll back the enclosing transaction after a failed or aborted COPY before continuing.
A [SQLSTATE exception](Error-Handling.md#structured-diagnostics) from `commit()` can identify the violated constraint in `e.diagnostics.constraint_name` and provide COPY-specific information in `e.diagnostics.context`. Both fields are optional.

### Writer callbacks

Recursive calls to `insert()`, `insert_raw()`, `commit()` or `abort()` on the same writer throw `std::logic_error`.
This applies during parameter conversion, serialization, transmission, commit and both explicit and automatic abort.
`insert()` rejects recursive calls and calls on a finished writer before constructing parameter traits or invoking `to_taopq()`.

During typed insertion, the [connection callback restrictions](Connection.md#callback-reentrancy) cover both parameter conversion and serialization into the COPY buffer.
Keep the writer alive throughout each operation. The recursion check provides no synchronization between threads.
The [logging mechanism](Connection.md#logging) suppresses exceptions from logging callbacks. Catch the exception inside the callback if you need to observe it.

## Reading Rows

Call `get_row()` until it returns `false` to complete the transfer. Convert or copy each row's data before fetching the next row because the reader reuses its row storage.

If the reader detects a malformed row, such as an invalid escape or an unexpected column count, `get_row()` throws [`tao::pq::result_error`](Error-Handling.md#result-errors).
Iteration and container conversion propagate the exception. See [recovering from read errors](#recovering-from-read-errors) for the reader state after a failure.

```c++
tao::pq::table_reader reader( connection->direct(), "COPY users ( name, age ) TO STDOUT" );
while( reader.get_row() ) {
   const auto [ name, age ] = reader.row().as< std::tuple< std::string, int > >();
   std::cout << name << ' ' << age << '\n';
}
```

You can also iterate over `table_reader` as a C++23 input range. Its public `const_iterator` reads one row at a time.
Calling `begin()` or `cbegin()` fetches the next row. Each increment reads another row, and reaching the end completes the transfer.

```c++
tao::pq::table_reader reader( connection->direct(), "COPY users ( name, age ) TO STDOUT" );
for( const auto row : reader ) {
   for( const auto field : row ) {
      if( !field.is_null() ) {
         std::cout << field.get() << '\n';
      }
   }
}
```

The reader is single-pass. Iterator copies share the same stream. Postfix increment returns `void` because the previous row's storage is reused.
Read the current row with `*it` or `it->member` before advancing. To retain data across reads, convert it to owning values such as `std::string`.
See [range adaptors and COPY consumption](#range-adaptors-and-copy-consumption) before limiting a loop with `std::views::take`.

Both blocking and nonblocking readers use `table_row` and `table_field`. Each [row conversion](Result-Type-Conversion.md#checking-conversion-support) must support `table_row`, including conversions nested inside other types.
The blocking reader's `as_container<C>()`, `vector()` and `map()` use the same [container requirements](Result.md#container-conversions) as ordinary results and additionally require a [self-contained](Result-Type-Conversion.md#self-contained-and-borrowed-results) element type.
For `vector<T>()` this element type is `T`. For `map<K, V>()` it is the entire `std::pair< const K, V >`, including when you provide a custom conversion for the pair.
For example, use `reader.vector< std::string >()` to collect a single text column.
The compiler rejects `reader.vector< std::string_view >()` because advancing the reader would invalidate the stored views.
To avoid copies, use [`reader.iter< std::string_view >()`](#typed-copy-iteration) or `row.as< std::string_view >()` and finish using each view before the next read.

Use `as_container<C>()` for other containers. For example, a multimap keeps all the names for each age.

```c++
#include <map>
#include <string>

tao::pq::table_reader reader( connection->direct(), "COPY users ( age, name ) TO STDOUT" );
const auto names = reader.as_container< std::multimap< int, std::string > >();
```

The [migration table](Result.md#migrating-container-conversions) lists each removed shortcut and its replacement.

Within the current row, `table_row` is a sized random-access range. Its public `const_iterator` yields `table_field` views by value, with the same indexing and [iteration semantics](Result.md#query-results) as a query row.
Use `row.rbegin()` and `row.rend()` to visit fields from last to first within a row or slice. The reader itself remains forward-only and single-pass.
Advancing a field iterator leaves previously obtained field views unchanged.

Like `row`, `table_row` models `std::ranges::view` and `std::ranges::borrowed_range`.
Each field and field iterator copies the row or slice view, so it survives destruction or reassignment of that view.
The copies still borrow the current COPY buffer. All row and field views and field iterators expire when the reader reads again, cancels the transfer or is destroyed.

### Typed COPY iteration

Use `reader.iter<T>()` on a named, non-const blocking reader to convert each row on demand.
As with [`result::iter()`](Result.md#typed-iteration), `iter<T, U, ...>()` is shorthand for `iter<std::tuple<T, U, ...>>()`.
For example, `reader.iter< const int, std::string_view >()` preserves the const integer and borrows the text from the current COPY row.
The complete type must support [`table_row::as<T>()`](Result-Type-Conversion.md#checking-conversion-support). A single type can consume several columns.

```c++
tao::pq::table_reader reader( connection->direct(), "COPY (VALUES (1, 'Ada'), (2, 'Grace')) TO STDOUT" );
for( const auto& [ id, name ] : reader.iter< int, std::string_view >() ) {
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

**References and views into the current COPY row expire on the next read, cancellation or reader destruction.** This includes views inside tuples and custom types.
References to independently owned objects follow the lifetime of those objects.
Collecting `reader.iter<std::string_view>()` with `std::ranges::to<std::vector>()` leaves expired views.
Use `reader.vector<std::string>()` to retain the strings or `reader.iter<std::string>()` to transform owning values before collection.

### Range adaptors and COPY consumption

Unlike a [query result](Result.md#ranges-and-views), a blocking reader fetches data as you iterate.
An adaptor can read more rows than it yields. Each read can block, throw or invalidate borrowed data.
Collecting `table_row` objects or `std::string_view` values from a transform view leaves you with expired views as the reader advances.
Use owning values when collecting rows.

With [C++23 `std::ranges::to`](Result.md#collecting-a-view-with-stdrangesto), you can collect values computed from the current row.
Here each string view is used only to count bytes. The vector stores the counts and remains valid after COPY finishes.

```c++
tao::pq::table_reader reader( connection->direct(), "COPY (VALUES ('Ada'), ('Grace') ORDER BY 1) TO STDOUT" );
const auto lengths = reader.iter< std::string_view >()
                     | std::views::transform( []( std::string_view name ) { return name.size(); } )
                     | std::ranges::to< std::vector >();  // { 3, 5 }
```

To send the values as one array, [`tao::pq::as_array()`](Parameter-Type-Conversion.md#explicit-array-conversion) encodes each view before the next read.
The resulting parameter owns the complete array text. If conversion throws, the reader might be partway through the transfer.
See [finishing a transfer](#finishing-a-transfer) before reusing the connection.

```c++
tao::pq::table_reader reader( connection->direct(), "COPY (VALUES ('a,b'), ('NULL')) TO STDOUT" );
const auto names = tao::pq::as_array( reader.iter< std::string_view >() );
const auto rows = connection->execute( "SELECT $1::text[]", names );
```

**If you need to resume at the next unread row**, check the limit before calling `get_row()`.
This example reads two rows and then collects the remaining two.

```c++
tao::pq::table_reader reader( connection->direct(), "COPY (SELECT generate_series(1, 4)) TO STDOUT" );
for( int i = 0; i < 2 && reader.get_row(); ++i ) {
   std::cout << reader.row().as< int >() << '\n';  // 1, 2
}
const auto rest = reader.vector< int >();          // 3, 4
```

By comparison, a loop over `reader | std::views::take( 2 )` or `reader.iter<int>() | std::views::take( 2 )` fetches the third row on its final increment.
With the same four rows and a fresh reader, the third row is still accessible through `row()`. The next read advances past it.

```c++
tao::pq::table_reader reader( connection->direct(), "COPY (SELECT generate_series(1, 4)) TO STDOUT" );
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

```c++
tao::pq::table_reader reader( tr, "COPY users TO STDOUT" );
std::vector< std::string > chunks;
for( auto chunk = reader.get_raw_data(); !chunk.empty(); chunk = reader.get_raw_data() ) {
   chunks.emplace_back( chunk );
}
```

You can still collect self-contained values directly from a temporary reader.
A range-based loop also keeps a temporary reader alive until the loop ends. Finish using each borrowed value before advancing.

```c++
const auto names = tao::pq::table_reader( tr, "COPY users ( name ) TO STDOUT" ).vector< std::string >();

for( const auto row : tao::pq::table_reader( tr, "COPY users ( name ) TO STDOUT" ) ) {
   std::cout << row.as< std::string_view >() << '\n';
}
```

### Row access and bounds

A `table_row` converts implicitly to a [registered aggregate](Aggregate-Support.md#direct-result-conversion) when all members support COPY input. Use `as<T>()` for explicit conversion.
Both `table_row` and `table_field` are final, copyable views. Obtain a row from `reader.row()` or a reader iterator, then access its fields by index or iteration. Use `slice()` to select columns.
To add behavior, store a copy of the view as a member. Copying the view borrows the same fields and does not extend their lifetime.

`reader.row()` requires a successfully parsed row. It throws `std::logic_error` before the first row, between a raw read and parsing, after a parsing failure, during binary COPY and after cancellation or completion.
Dereferencing a reader iterator without a current row, including the end iterator, also throws `std::logic_error`.

While the reader is alive and has no parsed row, reading a value through a previously obtained row or field also throws `std::logic_error`.
Once another row has been parsed, the reader cannot distinguish old views from current ones. Always obtain fresh views after advancing.

Column indices start at zero and are relative to the current row or slice. Use `at()` for checked field access. `operator[]` constructs a field view without checking the index.
`at()`, `get()` and `is_null()` throw `std::out_of_range` for invalid columns. A parsed zero-column row is valid and has no accessible fields.
`slice(offset, count)` throws `std::invalid_argument` for a zero count and `std::out_of_range` if the requested columns exceed the current view.
Failed access does not advance the reader or change the buffered data.

### SQL NULL and field text

Blocking and nonblocking text COPY readers follow the same rules as [ordinary result fields](Result.md#fields).
`row.get(column)` and `field.get()` return a non-null pointer to the decoded, zero-terminated text or throw `tao::pq::conversion_error` for SQL NULL.
The error reports the zero-based column in the full COPY row, even when you access it through a slice.

| Field | `is_null()` | `size()` | `view()` |
|---|---|---|---|
| SQL NULL | `true` | 0 | Throws `conversion_error` |
| Empty text | `false` | 0 | Empty `std::string_view` |
| `ä` in UTF-8 | `false` | 2 | View of `ä` |

`table_field::size()` counts decoded bytes excluding the terminator. For example, an escaped tab occupies one decoded byte.
Both `size()` and `view()` scan the field in linear time without allocating or copying. If you need both the text and its length, call `view()` once and use the returned view's `size()`.
The pointer and view borrow the current row. Copy any text you need to keep before the next read, cancellation or destruction of the reader.

Use `row.optional<T>(column)` or `field.optional<T>()` to receive an empty optional for SQL NULL.
The same [optional result requirements](Result-Type-Conversion.md#optional-result-requirements) apply to query and COPY helpers. The optional conversion must support COPY rows.
Direct conversions to `T` honor a custom [`result_traits<T>::null()`](Result-Type-Conversion.md#direct-and-row-conversions), which must return exactly `T`.
The low-level [`reader.fields()`](#accessing-copy-fields-directly) span represents SQL NULL as `nullptr`.

### Recovering from read errors

See [Recovery](Error-Handling.md#recovery) for transaction and connection handling after COPY ends or fails.

COPY is forward-only. If `vector()` or another container conversion throws, it destroys the container it was building. Rows already consumed cannot be replayed. A subsequent container conversion starts at the next unread row.
Before constructing the container or reading any data, the reader checks that the container's `value_type` expects exactly the number of columns announced by COPY.
This check applies even to an empty stream and after completion or cancellation.
A mismatch throws `tao::pq::result_error` and leaves the reader unchanged. The current row and its borrowed values remain valid, and you can retry with a matching type without losing any unread rows.

If constructing the container throws, collection has consumed no rows. If converting or inserting an element throws, the parsed row remains available through `row()`.
If you process rows in a loop, any work you completed before the exception remains your responsibility.

When you catch an exception while the reader is still alive, the next step depends on where the error occurred.

| Failure | Reader state and recovery |
|---|---|
| Malformed text row (`tao::pq::result_error`) | The reader discards the failed row. You can read the next row or cancel the transfer. |
| Field conversion (`tao::pq::conversion_error`) | The parsed row remains available. Inspect it with `row()` or try another conversion before advancing. |
| Typed access to binary COPY (`std::logic_error`) | The binary stream is unchanged. Continue with [raw reads](#reading-binary-copy-data). |
| PostgreSQL reports an error at the end of COPY | The reader releases its transaction guard. Roll back an aborted transaction or savepoint before continuing. |
| Invalid [COPY completion tag](#finishing-a-transfer) (`tao::pq::result_error`) | The reader is finished and has released its transaction guard. The connection remains usable after the complete response has been consumed. |

Local parsing and conversion failures leave COPY active. If the reader goes out of scope during exception handling, its destructor attempts to drain the stream.
After a successful drain you can continue using the same transaction. A later server error during cleanup can still abort the transaction. The original exception continues to propagate.

### Reader callbacks

While a reader is reading, parsing, converting, collecting, cancelling or draining COPY, keep that reader alive and let the operation finish.
Recursive calls to `get_raw_data()`, `parse_row()`, `get_row()` or `cancel()` on the same reader throw `std::logic_error` before changing its state.
The same applies to `begin()`, `cbegin()`, advancing a reader iterator and starting another container conversion.
The guard covers the entire collection, including container construction, insertion and cleanup during exception handling.

Row and field conversions may inspect the current row and perform nested conversions, including conversions of other columns.
For example, a custom `from_taopq()` can read another field through an alias of the reader, but calling `reader.get_row()` would throw before replacing the buffer.
If the exception escapes a conversion, you can inspect the same row, retry the conversion, advance or cancel once the outer operation has unwound.
Borrowed values still expire on the next read, cancellation or destruction of the reader.

You can still inspect `columns()`, `has_row()` and `fields()`. A row being read becomes available only after parsing succeeds.

The [logging mechanism](Connection.md#logging) suppresses uncaught exceptions from logging callbacks, so the outer operation continues.
An exception escaping a custom polling callback propagates to the caller during a read. The reader releases its reentrancy guard even when an exception escapes.
The guard does not synchronize threads or protect against destroying the reader from a callback.

### Finishing a transfer

The reader or writer holds a guard that keeps the supplied transaction and its connection alive for the duration of COPY.
Finish the transfer before issuing other statements on that connection. Reading through the end releases the guard even if the reader remains in scope.

Starting COPY, reading a row, writing a buffer and finishing the transfer each use their own [relative timeout](Connection.md#timeouts).
Set a connection deadline to limit the whole synchronous transfer. Expiry before sending the COPY statement leaves the connection usable.
During COPY, expiry can close the connection even when rows or writes are buffered. Draining, aborting and destructor cleanup observe the same absolute limit.
A blocking cancellation request already in progress cannot be interrupted by this deadline.
The read that reaches the end of the stream keeps its deadline while consuming the final result.
Likewise, `writer.commit()` uses one deadline to send the end marker and receive the response.

On successful completion, both the reader and `writer.commit()` require PostgreSQL's `COPY count` command tag.
The count must be an unsigned decimal integer that fits in `std::size_t`. The writer returns the count. The reader validates it without comparing it to the number of rows the application read.
An unrelated tag or an invalid count throws `tao::pq::result_error` on the read that reaches the end of the stream or on `commit()`.
The same check applies to `reader.cancel()` if PostgreSQL completed COPY successfully before cancellation took effect.
Validation takes place after consuming the complete response, so a tag error alone leaves the connection usable.

In autocommit mode, a deferred constraint can fail after PostgreSQL reports the COPY count.
The final read or `writer.commit()` then throws the [SQLSTATE exception](Error-Handling.md#sqlstate) with the server's diagnostics.
The transfer is finished and the connection can be reused after the complete error response. In an explicit transaction, deferred checks can instead fail at [transaction commit](Transaction.md#committing-a-transaction).

If you stop reading early, the reader's destructor drains the remaining rows. This can block until the transfer completes. Read through the end yourself to receive any errors from PostgreSQL.
If the destructor encounters a server error or an invalid command tag while draining the stream, it suppresses the exception. A [`table_reader.destructor_cleanup_failed` logging callback](Connection.md#failure-and-cleanup-events) can capture it with `std::current_exception()` for later inspection.

To ask PostgreSQL to stop producing rows, call `reader.cancel()`. The reader discards buffered rows and releases the transaction guard. If cancellation reaches the server before COPY finishes, an explicit transaction will need a rollback. Calling `cancel()` again has no effect.

If taoPQ cannot consume the final COPY response, it closes the connection.
Destroying an active reader or writer during [notification delivery](Connection.md#using-a-connection-during-notification-delivery) on the same connection also closes it.
The destructor skips the drain or abort and reports the failure through `table_reader.destructor_cleanup_failed` or `table_writer.destructor_cleanup_failed`.

### Accessing COPY fields directly

The public `table_reader` interface provides three ways to read COPY data.

| Access | Operation | Result |
|---|---|---|
| Encoded bytes | `get_raw_data()` | Advances and borrows the next chunk as a `std::string_view` |
| Decoded fields | `fields()` | Borrows the current row's field pointers as a `std::span< const char* const >` |
| Typed values | `row()` | Returns a borrowed `table_row` for conversion with `get<T>()` or `as<T>()` |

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
The view expires on the next read, cancellation, destruction of the reader or a parsing failure.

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

`parse_row()` returns `true` for a successfully decoded row, including on repeated calls. It returns `false` when there is no buffered row.
On malformed input it throws `tao::pq::result_error` and discards the failed row. Then `has_row()` is false, `fields()` is empty and another `parse_row()` returns `false`.
Only call `row()` when `has_row()` is true.

The span is empty before parsing, after cancellation and at the end of the transfer. Use `has_row()` to distinguish a parsed zero-column row from an unavailable row. Obtain a fresh span for each row. Copy any field values you need before the next read, cancellation or destruction of the reader.

### Reading binary COPY data

The reader detects `FORMAT binary` from PostgreSQL's initial COPY response. Use `get_raw_data()` to read the complete stream, including its binary header and trailer.
Each nonempty view borrows a chunk of bytes that can contain embedded NULs. Use its size and consume or copy the bytes before the next read, cancellation or destruction of the reader.

```c++
tao::pq::table_reader reader( tr, "COPY users TO STDOUT WITH (FORMAT binary)" );
for( auto chunk = reader.get_raw_data(); !chunk.empty(); chunk = reader.get_raw_data() ) {
   process_bytes( chunk );
}
```

During binary COPY, `get_row()`, iteration and container conversion throw `std::logic_error` before fetching data.
Calling `parse_row()` on a buffered binary chunk throws the same exception and leaves the view and its bytes intact.
With no buffered data, `parse_row()` still returns `false`. You can continue reading raw bytes after a rejected typed operation.
`has_row()` remains false and `fields()` stays empty because both describe decoded fields.

## Nonblocking COPY

Use `table_reader::start()` and `table_writer::start()` for an [event loop](Connection.md#event-loop).
They return move-only `nonblocking_table_reader` and `nonblocking_table_writer` handles. Each handle owns its transfer exclusively.
The [runnable example](../example/nonblocking_copy/main.cpp) creates a temporary table and writes and reads 100,000 rows under one deadline.

The example checks its [absolute deadline](Connection.md#notifications-and-deadlines) before each insertion, each attempt to finish writing and each [batch of up to 64 rows](../example/nonblocking_copy/read_batch.hpp), even when all data is buffered.
On expiry, destroying an unfinished transfer closes the connection without a cleanup grace period. In a direct transaction, losing the connection after sending the COPY end marker but before receiving confirmation can leave the write outcome unknown. Check the database before retrying.

Both factories take the same current transaction, [statement and parameters](Statement.md#statement-types) as the corresponding constructor.
The transaction is retained. Statement text, prepared identifiers and borrowed parameter data need to stay valid and unchanged only until `start()` returns, including during conversion and logging callbacks.
The usual [parameter ownership rules](Parameter-Type-Conversion.md) apply. Startup submits the command immediately.

Call `poll()` immediately to read the initial server response. Once it returns true, `columns()` reports the number of columns and the transfer can begin.
Whenever a step is pending, follow the [common polling protocol](Connection.md#polling-an-attempt). Use `interest()` to watch for reading and, when requested, writing. Repeat the same step on either event.
Follow the [readiness and rearming rules](Connection.md#readiness-and-event-triggering). After a row, try the next step before sleeping, since libpq may already have the data.
If you yield after a batch, schedule a continuation to resume reading even if no new socket event arrives.
The handles flush and consume input internally. They never wait for socket readiness, use a synchronous timeout or call the configured polling callback.
Callbacks, serialization, parsing and memory allocation run on the calling thread.

These examples use a small external wait. In an event loop register the same interests and your own timer.

```c++
void wait_for_copy( const auto& transfer, pg_usec_time_t deadline )
{
   const auto [ socket, read, write ] = transfer.interest();
   if( PQgetCurrentTimeUSec() >= deadline ||
       PQsocketPoll( socket, read, write, deadline ) != 1 ) {
      throw std::runtime_error( "COPY wait failed or timed out" );
   }
}
```

### Reading without waiting

```c++
auto reader = tao::pq::table_reader::start( tr, "COPY users (name, age) TO STDOUT" );
while( !reader.poll() ) {
   wait_for_copy( reader, deadline );
}

while( true ) {
   const auto status = reader.try_get_row();
   if( status == tao::pq::copy_read_status::done ) {
      break;
   }
   if( status == tao::pq::copy_read_status::pending ) {
      wait_for_copy( reader, deadline );
      continue;
   }
   const auto [ name, age ] = reader.row().pair< std::string, int >();
   process( name, age );
}
```

| `try_get_row()` | `try_get_raw_data()` | Meaning |
| --- | --- | --- |
| `copy_read_status::pending` | `std::nullopt` | Wait for readiness and repeat the read. |
| `copy_read_status::row` | Nonempty `std::string_view` | A parsed row or raw chunk is available. |
| `copy_read_status::done` | Engaged optional containing an empty view | The final response was consumed and the COPY count validated. |

The return type of `try_get_row()`, `copy_read_status`, is available from `<tao/pq/copy_read_status.hpp>`.
Stream insertion and `std::format` produce `pending`, `row`, `done` or `<unknown>` for an unrecognized value.
The underlying type changed to `std::uint8_t`. Rebuild the library and applications together when upgrading.

The last row can precede completion. Continue reading until the terminal result to observe late errors.
Use `row()`, `fields()`, `has_row()` and `parse_row()` as with the synchronous reader.
Raw reads support CSV and binary COPY. For binary COPY, `try_get_row()` and parsing a buffered chunk with `parse_row()` throw `std::logic_error` without consuming data. Typed reads require the [default text format](#copy-format-and-encoding).
Malformed text discards the affected row. A field conversion failure leaves the row available.

Rows, fields, spans and raw bytes borrow the transfer's storage. Moving the reader between calls preserves them.
The next read or drain invalidates them even if it returns pending. Destroying or overwriting the owning reader also invalidates them.
Parsing modifies raw bytes in place. Copy any bytes you need before parsing.

To stop reading early, call `try_drain()` until it returns true. It discards remaining rows and checks the final response. Once draining starts, continue with `try_drain()`.
To stop the server too, obtain a [cancellation handle](Connection.md#nonblocking-query-cancellation) **before** starting COPY.
Drive `cancel_start()` on its own socket while continuing the drain on the original connection.
Draining raises `query_canceled` if cancellation takes effect and can succeed if COPY finishes first. Settle both operations before reusing the connection.

#### Reading in batches

To share the event loop with other work, limit how many rows a callback processes. The [runnable example](../example/nonblocking_copy/main.cpp) reads up to 64 rows per batch.
In this pseudocode, the application retains the reader across callbacks and schedules the same callback again on readiness or after yielding.

```text
read_batch():
    repeat up to 64 times:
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

Only a pending read requires socket readiness. Posting the next batch lets other callbacks run while preserving progress on [buffered input](Connection.md#buffered-data-and-fairness).
If the consumer cannot accept more data, pause and post the continuation when it has capacity again. Copy any borrowed values needed after the next read.

One `try_drain()` call can discard all available data. To limit work per callback, choose incremental discarding **before** starting a drain.
Use the same loop with `try_get_raw_data()` and ignore each nonempty chunk. On `std::nullopt`, wait for the requested readiness. An engaged empty view signals completion.
Keep reading through the final response so that late server errors propagate. Discarding data does not cancel the query.

### Writing without waiting

```c++
auto writer = tao::pq::table_writer::start( tr, "COPY users (name, age) FROM STDIN" );
while( !writer.poll() ) {
   wait_for_copy( writer, deadline );
}
for( const auto& user : users ) {
   writer.insert( user.name, user.age );
   while( !writer.poll() ) {
      wait_for_copy( writer, deadline );
   }
}
std::optional< std::size_t > count;
while( !( count = writer.try_commit() ) ) {
   wait_for_copy( writer, deadline );
}
```

Submit each insertion **exactly once**. `insert()` serializes a complete row into writer-owned storage.
`insert_raw()` copies the supplied text or binary bytes, including any embedded NULs in sized input.
The same [format and width checks](#writing-rows) apply. Conversion or serialization failure sends none of the row and leaves the writer available.
Both calls attempt immediate transmission. You can release the input when the call returns.

The writer retains at most one logical insertion and resumes at the first unsent byte.
Large writes are sent to libpq in chunks of at most 1 MiB. A single insertion or `poll()` can send many such chunks if the socket stays writable.
To limit copying and submission work, feed `insert_raw()` bounded buffers, for example 64 KiB at a time. Buffer boundaries can fall inside fields or rows. Preserve the exact byte sequence of the COPY stream.
For typed `insert()`, the unit of work is a complete row, so consider the size of individual fields too.

Call `poll()` until it returns true before submitting another insertion. Inserting while a write is pending throws `std::logic_error`.
Pause the producer while an insertion is pending. If several insertions complete immediately, yield after a batch and post a continuation to submit the next buffer.
Readiness means the writer can accept the next insertion. Small writes may remain buffered in libpq and PostgreSQL can still reject the data.

* `try_commit()` resumes any pending insertion, queues the end marker once, flushes output and checks the complete response. An empty optional means pending. An engaged optional contains the validated row count, including zero for an empty transfer. Commit any enclosing transaction separately.
* `try_abort()` discards unsent application data, requests failure and returns false while pending. It returns true after consuming a `57014` response, even if an independent cancellation reached PostgreSQL first. The same [abort rules](#aborting-copy-and-handling-errors) apply to other errors and unexpected success. Roll back an enclosing transaction or savepoint after abort.

Once either finish operation begins, repeat only that operation until completion. Switching between commit and abort or inserting more data throws `std::logic_error`.

### COPY ownership and recovery

You can move a handle between calls, including after a step returns pending. Continue the same step on the new handle.
Moving a writer preserves any unsent bytes. Do not resubmit the insertion.

Keep the handle alive and in place throughout each call and while converting a borrowed row or field.
This includes callbacks such as logging, parameter serialization and result conversion. A callback must not move, overwrite or destroy the active handle.
If a callback needs to stop the transfer, record that decision and act on it after the call returns.

The handle retains exclusive access to the connection, including any pool checkout, until completion.
Competing commands, manual socket I/O, pipeline operations and recursive transfer operations throw `std::logic_error`.
This includes reading, parsing or draining the reader during row or field conversion. Nested reads of the current row's fields are allowed.
As with other [nonblocking operations](Transaction.md#ownership-and-recovery), keep an explicit transaction alive and finish it separately to avoid [destructor cleanup](Transaction.md#transaction-destruction).
If transfer completion releases its last owner, taoPQ closes the connection to avoid a blocking rollback.
After completion, use the transaction or connection for further work. Polling, reading, writing or finishing again throws `std::logic_error`.

* Invalid transaction order, pipeline mode and parameter conversion errors before submission leave existing work alone.
* A non-COPY command is consumed before raising an error. A fully consumed SQL error preserves its diagnostics. An explicit transaction may require rollback. The [final command tag and late error rules](#finishing-a-transfer) apply in both directions.
* An unexpected COPY direction, transport failure or incomplete protocol response closes the connection. A hard deadline can be enforced with `connection::close()`. Check the outcome before repeating a write in autocommit mode.
* Destroying or overwriting an unfinished handle closes the connection immediately, including during startup. The destructor never waits, sends cancellation, drains rows or attempts an abort. Use explicit draining or abortion to preserve the session.

## Migrating earlier COPY reader code

The layouts of `table_reader`, `nonblocking_table_reader` and `nonblocking_table_writer` changed with exclusive ownership of nonblocking COPY state.
Rebuild the library and applications together. Check callbacks against the [handle lifetime requirements](#copy-ownership-and-recovery).

**Behavior change for SQL NULL.** Earlier versions returned `nullptr` from `table_row::get(column)` and `table_field::get()` for SQL NULL. Both now throw `tao::pq::conversion_error`.
Replace checks such as `if( const auto* text = row.get( 0 ) )` with an explicit nullable conversion.

```c++
if( const auto text = row.optional< std::string_view >( 0 ) ) {
   std::cout << *text << '\n';  // Includes empty text.
}

// For an API that expects a nullable C string.
const char* value = row.optional< const char* >( 0 ).value_or( nullptr );
```

The low-level reader methods are part of the supported public API. The following renames have no compatibility aliases.

| Previous name | Current name | Purpose |
|---|---|---|
| `parse_data()` | `parse_row()` | Decode the buffered text row without advancing |
| `has_data()` | `has_row()` | Check whether a parsed row is available |
| `raw_data()` | `fields()` | Borrow the current row's decoded field pointers |

Code that used `capacity()` on the former vector should use `reader.columns()` for the expected field count.

## Synopsis

The synopsis omits `[[nodiscard]]` attributes and shows deduced return types explicitly except for `iter()`. The [statement parameter limit](Statement.md#positional-parameters) applies to both constructors.

```c++
namespace tao::pq
{
   class transaction;
   class nonblocking_table_reader;
   class nonblocking_table_writer;

   class table_writer final
   {
   public:
      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      table_writer( const std::shared_ptr< transaction >& transaction, S&& statement, As&&... as );

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      static auto start( const std::shared_ptr< transaction >& parent, S&& statement, As&&... as )
         -> nonblocking_table_writer;

      ~table_writer();

      table_writer( const table_writer& ) = delete;
      table_writer( table_writer&& ) = delete;
      void operator=( const table_writer& ) = delete;
      void operator=( table_writer&& ) = delete;

      auto columns() const noexcept -> std::size_t;

      template< text_type T >
      void insert_raw( T&& data );

      void insert_raw( binary_view data );

      template< typename... As >
         requires internal::copy_parameters< As... >
      void insert( As&&... as );

      auto commit() -> std::size_t;
      void abort();
   };

   struct null_t;

   class table_row;
   class table_field;

   class table_reader final
   {
   public:
      class const_iterator
      {
      public:
         using value_type = table_row;
         using difference_type = std::ptrdiff_t;
         using reference = table_row;
         using pointer = internal::arrow_proxy< table_row >;
         using iterator_concept = std::input_iterator_tag;

         const_iterator() = default;
         auto operator*() const -> reference;
         auto operator->() const -> pointer;
         auto operator++() -> const_iterator&;
         void operator++( int );
         bool operator==( const const_iterator& ) const noexcept;
      };

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      table_reader( const std::shared_ptr< transaction >& transaction, S&& statement, As&&... as );

      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      static auto start( const std::shared_ptr< transaction >& parent, S&& statement, As&&... as )
         -> nonblocking_table_reader;

      ~table_reader();

      table_reader( const table_reader& ) = delete;
      table_reader( table_reader&& ) = delete;
      void operator=( const table_reader& ) = delete;
      void operator=( table_reader&& ) = delete;

      void cancel();

      auto columns() const noexcept -> std::size_t;

      auto get_raw_data() & -> std::string_view;
      bool parse_row();

      bool get_row();
      bool has_row() const noexcept;

      auto fields() const& noexcept
         -> std::span< const char* const >;
      auto fields() const&& -> std::span< const char* const > = delete;

      auto row() & -> table_row;

      auto begin() & -> const_iterator;
      auto end() noexcept -> const_iterator;

      auto cbegin() & -> const_iterator;
      auto cend() noexcept -> const_iterator;

      template< internal::result_type_for< table_row > T >
      [[nodiscard]] auto iter() &;

      template< internal::result_element T, internal::result_element U, internal::result_element... Ts >
         requires internal::result_type_for< std::tuple< T, U, Ts... >, table_row >
      [[nodiscard]] auto iter() &;

      template< typename T >
         requires internal::result_container< T, table_row >
      [[nodiscard]] auto as_container() -> T;

      template< internal::vector_element T, typename... Ts >
         requires internal::result_container< std::vector< T, Ts... >, table_row >
      [[nodiscard]] auto vector() -> std::vector< T, Ts... >;

      template< internal::container_object K, internal::mapped_element V, typename... Ts >
         requires internal::result_container< std::map< K, V, Ts... >, table_row >
      [[nodiscard]] auto map() -> std::map< K, V, Ts... >;
   };

   class table_row final
   {
   public:
      using value_type = table_field;
      using size_type = std::size_t;
      using difference_type = std::ptrdiff_t;

      using reference = value_type;
      using const_reference = value_type;

      using const_iterator = internal::view_iterator< table_row, value_type >;
      using iterator = const_iterator;
      using const_reverse_iterator = internal::reverse_view_iterator< table_row, value_type >;
      using reverse_iterator = const_reverse_iterator;

      auto slice( const std::size_t offset, const std::size_t in_columns ) const -> table_row;

      auto columns() const noexcept -> std::size_t;

      // iteration
      auto begin() const noexcept -> const_iterator;
      auto end() const noexcept -> const_iterator;

      auto cbegin() const noexcept -> const_iterator;
      auto cend() const noexcept -> const_iterator;

      auto rbegin() const noexcept -> const_reverse_iterator;
      auto rend() const noexcept -> const_reverse_iterator;

      auto crbegin() const noexcept -> const_reverse_iterator;
      auto crend() const noexcept -> const_reverse_iterator;

      bool is_null( const std::size_t column ) const;
      auto get( const std::size_t column ) const -> const char*;

      template< result_type_direct T >
      auto get( const std::size_t column ) const -> T;

      template< result_type_composite T >
      auto get( const std::size_t column ) const -> T;

      template< internal::optional_result_for< table_row > T >
      auto optional( const std::size_t column ) const -> std::optional< T >;

      template< result_type T >
      auto as() const -> T;

      template< typename T >  // registered aggregate with COPY result conversion
      operator T() const;

      template< internal::optional_result_for< table_row > T >
      auto optional() const -> std::optional< T >;

      template< internal::result_element T, internal::result_element U >
         requires internal::result_type_for< std::pair< T, U >, table_row >
      [[nodiscard]] auto pair() const -> std::pair< T, U >;

      template< internal::result_element... Ts >
         requires internal::result_type_for< std::tuple< Ts... >, table_row >
      [[nodiscard]] auto tuple() const -> std::tuple< Ts... >;

      auto at( const std::size_t column ) const -> table_field;
      auto operator[]( const std::size_t column ) const noexcept -> table_field;
   };

   class table_field final
   {
   public:
      auto index() const noexcept -> std::size_t;

      bool is_null() const;
      auto size() const -> std::size_t;
      auto view() const -> std::string_view;
      auto get() const -> const char*;

      template< result_type T >
         requires( result_traits_size< T > == 1 )
      auto as() const -> T;

      template< internal::optional_result_for< table_row > T >
         requires( result_traits_size< T > == 1 )
      auto optional() const -> std::optional< T >;

      bool operator==( null_t ) const;
   };
}
```

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
