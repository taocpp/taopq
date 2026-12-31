# Result

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

A `tao::pq::result` owns a response from PostgreSQL. It can contain rows, a command tag, metadata or a pipeline marker.
Row and column counts are independent. A row can have zero fields.
All access and conversion here is local. Reading another [streamed result](Transaction.md#streaming-query-results) requires a separate operation.

For one value, call `as<T>()` on the result. With an [open connection](Connection.md#creating-a-connection), this prints the current database name. Include `<tao/pq.hpp>`, `<string>` and `<iostream>`.

```c++
const auto result = connection->execute(
   "SELECT current_database()" );
const auto name = result.as< std::string >();
std::cout << name << '\n';
```

[Choose a conversion](#expected-rows-and-columns) · [Read many rows](#typed-iteration) · [Check a command](#non-query-results) · [Synopsis](#synopsis)

## Synopsis

Choose by the number of rows you expect. Use [`result_traits`](Result-Type-Conversion.md) for conversion and [check lifetimes](#borrowing-and-temporaries) before returning a view.

### Converting rows

| Method | Expected rows | Result |
|---|---|---|
| [`as<T>()`](#expected-rows-and-columns) | One | `T` |
| [`pair<T, U>()`, `tuple<Ts...>()`](#pairs-and-tuples) | One | `std::pair` or `std::tuple` |
| [`optional<T>()`](#expected-rows-and-columns) | Zero or one | `std::optional<T>` |
| [`iter<Ts...>()`](#typed-iteration) | Any | Lazy view that borrows or owns the result |
| [`vector<T>()`, `map<K, V>()`, `as_container<C>()`](#container-conversions) | Any | New container, possibly holding borrows |

### Inspecting a result

| Purpose | Methods |
|---|---|
| Count rows and columns | [`size()`, `empty()`, `columns()`](#basics) |
| Look up a column | [`name(i)`, `index(name)`](#column-names) |
| Borrow rows | [`at(i)`, `operator[](i)`](#row-access) or [`begin()`, `end()`](#row-and-field-iterators) |
| Test for NULL or borrow text | [`is_null(i, j)`, `get(i, j)`](#null-and-text-access) |
| Check completion | [`status()`](#result-status) · [`command_tag()`, `has_rows_affected()`, `rows_affected()`](#non-query-results) |
| Assert counts | [`expect_rows(n)`, `expect_columns(n)`, `expect_rows_affected(n)`](#explicit-result-assertions) return `void` on success |

<a id="rows-fields-and-ownership"></a>

### Rows and fields

- [Select a field or slice](#field-access) · [Read field text or test for NULL](#fields)
- [Convert a field](#field-data-conversion) · [Convert a row or part of it](#row-data-conversion)
- [Copy or replace a result](#copies-moves-and-assignment) · [Borrow from a temporary](#borrowing-and-temporaries)

<a id="metadata-and-native-access"></a>

### Metadata and libpq

- **Prepared inputs** · [`parameters()`, `parameter_type(i)`](#statement-parameters)
- **Output columns** · [`type(j)`, `type_modifier(j)`, `table(j)`, `table_column(j)`](#column-metadata)
- **Native result** · [`underlying_raw_ptr()`](#native-result-access) borrows a `PGresult*` or `const PGresult*` from an lvalue. It is `noexcept`. Never free the pointer or invalidate shared data.

### Reading this reference

**Shared guarantees.** Reads and conversions leave the result and existing views unchanged, even on failure. They cannot undo side effects of application code.
Keep the [original result alive and unchanged](#copies-moves-and-assignment) while using borrowed data.

**Reading the declarations.** In call summaries, `result`, `row` and `field` stand for named objects.
Member declarations use names from their class scope. Constraints in `internal` are implementation details.
In generic code, use public concepts or test the call in a dependent `requires` expression.

## Expected rows and columns

Use `result::as<T>()` when you expect one row and `result::optional<T>()` when the row can be absent.
Both convert the entire row locally. The result must have exactly `result_traits_size<T>` columns, even when it has no rows.

| Rows | `as<T>()` | `optional<T>()` |
|---|---|---|
| Zero | Throws `result_error` | `std::nullopt` |
| One | `T` | Engaged `std::optional<T>` |
| Multiple | Throws `result_error` | Throws `result_error` |

**SQL NULL** in an existing row differs from an absent row. For one row containing NULL, `optional<int>()` throws `tao::pq::conversion_error`.
Use `as<std::optional<int>>()` for exactly one row with a nullable integer.
If the row and its value can both be absent, see [composing optional results](Result-Type-Conversion.md#composing-optional-results).

<a id="converting-zero-or-one-row"></a>

### as() and optional()

<details class="custom-block details">
<summary><code>result.as&lt;T&gt;() → T</code></summary>

```c++
template< result_type T >
[[nodiscard]] auto as() const& -> T;

template< result_type T >
   requires( !self_contained_result_type< T > )
auto as() const&& = delete;
```

</details>

<details class="custom-block details">
<summary><code>result.optional&lt;T&gt;() → std::optional&lt;T&gt;</code></summary>

```c++
template< internal::optional_result T >
[[nodiscard]] auto optional() const& -> std::optional< T >;

template< result_type T >
   requires( !self_contained_result_type< T > )
auto optional() const&& = delete;
```

</details>

**Constraints.** Both functions require `T` to satisfy [`result_type`](Result-Type-Conversion.md#checking-conversion-support).
`optional<T>()` additionally requires a non-reference `T` constructible from `T&&`.
A [custom conversion for `std::optional<T>`](Result-Type-Conversion.md#optional-result-requirements) cannot relax these requirements.

**Lifetime.** On an rvalue result, both calls require a [self-contained result type](Result-Type-Conversion.md#self-contained-and-borrowed-results).
For a value that borrows from the result, keep the [named result alive and unchanged](#borrowing-and-temporaries), even when the value is inside an optional.

**Exceptions.** A row or column count mismatch throws [`tao::pq::result_error`](Error-Handling.md#result-errors).
A built-in conversion that cannot represent a value throws [`tao::pq::conversion_error`](Result-Type-Conversion.md#conversion-errors).
Exceptions from [custom conversions](Result-Type-Conversion.md#errors-in-custom-conversions) or construction of the contained value propagate unchanged.

**Exception safety.** On failure, the result and its views remain unchanged. You can try another conversion.
A failure does not undo [database writes](Result-Type-Conversion.md#after-a-conversion-failure) or side effects of application code.

<a id="converting-a-result-to-a-pair-or-tuple"></a>

### Pairs and tuples

<a id="pair-and-tuple-declarations"></a>

<details class="custom-block details">
<summary><code>result.pair&lt;T, U&gt;() → std::pair&lt;T, U&gt;</code></summary>

```c++
template< internal::result_element T, internal::result_element U >
   requires result_type< std::pair< T, U > >
[[nodiscard]] auto pair() const&;

template< internal::result_element T, internal::result_element U >
   requires( !self_contained_result_type< std::pair< T, U > > )
auto pair() const&& = delete;
```

</details>

<details class="custom-block details">
<summary><code>result.tuple&lt;Ts...&gt;() → std::tuple&lt;Ts...&gt;</code></summary>

```c++
template< internal::result_element... Ts >
   requires result_type< std::tuple< Ts... > >
[[nodiscard]] auto tuple() const&;

template< internal::result_element... Ts >
   requires( !self_contained_result_type< std::tuple< Ts... > > )
auto tuple() const&& = delete;
```

</details>

`pair<T, U>()` and `tuple<Ts...>()` call [`as<T>()`](#expected-rows-and-columns) with the corresponding `std::pair` or `std::tuple` type.
They require one row and return the converted pair or tuple by value.

Each element must be a non-reference type that satisfies `result_type` after removing top-level `const` and `volatile`.
The complete pair or tuple must also satisfy `result_type`. The [element types](Result-Type-Conversion.md#stdpair-t-u-) retain their qualifiers.
On a temporary or other rvalue result, the complete type must be self-contained.
The [exceptions and lifetime rules for `as<T>()`](#as-and-optional) apply.

<a id="column-counts-across-conversions"></a>

### Column counts

`row::as<T>()` and `table_row::as<T>()` require exactly `result_traits_size<T>` columns, including for slices.
Container conversions such as `vector()` and `map()` check the column count against the container's `value_type` before constructing the container, even for an empty result.
A count mismatch throws [`tao::pq::result_error`](Error-Handling.md#result-errors).

```c++
const auto rows = connection->execute(
   "SELECT $1, $2 WHERE FALSE", 1, 2 );

// Two columns match the pair, so the vector is empty.
const auto pairs = rows.vector< std::pair< int, int > >();

// A single int requires one column. Throws result_error.
const auto value = rows.optional< int >();
```

Commands without a result set have zero columns, so `optional<int>()` and `vector<int>()` both throw. Use `rows_affected()` when the command reports an affected row count.

### Reading a generated ID

Use `RETURNING` to read a generated value in the same command that inserts the row.
Suppose `users` has a generated `bigint` primary key `id` and a unique `email` column. Pass the email address as a `std::string`.
If a duplicate email should leave the existing row unchanged, use a [targeted conflict clause](Getting-Started.md#ignoring-a-duplicate).

```c++
const auto id = connection->execute(
   "INSERT INTO users (email) VALUES ($1) "
   "ON CONFLICT (email) DO NOTHING RETURNING id",
   email )
   .optional< std::int64_t >();
```

A successful insert returns the new ID. A skipped duplicate returns no row, so `id` is empty. To require an insert, omit the conflict clause and use `as<std::int64_t>()`.

The example uses autocommit. A [conversion failure](Result-Type-Conversion.md#after-a-conversion-failure) can occur after the insert commits.
If the write depends on successful conversion, run the statement through a [transaction](Transaction.md#creating-transactions) and convert the result before committing.

## Explicit result assertions

Use these checks when processing rows manually or verifying how many rows a statement affected.
They run in all builds and accept const and temporary results.

```c++
void expect_rows( std::size_t expected ) const;
void expect_columns( std::size_t expected ) const;
void expect_rows_affected( std::size_t expected ) const;
```

| Assertion | Exact count checked |
|---|---|
| `expect_rows(n)` | `size()`, the number of rows in this result |
| `expect_columns(n)` | `columns()`, even for empty results and prepared statement descriptions |
| `expect_rows_affected(n)` | `rows_affected()`, the count reported by PostgreSQL |

**Exceptions.** An unexpected count throws [`tao::pq::result_error`](Error-Handling.md#result-errors) with the expected and actual counts.
If PostgreSQL supplies no affected row count, as for `CREATE TABLE`, `expect_rows_affected()` throws `std::logic_error` even when you expect zero.
If the [affected row count](#non-query-results) cannot be converted to `std::size_t`, `expect_rows_affected()` throws `tao::pq::conversion_error` before comparing it.
An `UPDATE` that matches no rows reports zero, so `expect_rows_affected( 0 )` succeeds.

**Exception safety.** The checks inspect only the current result. They perform no database I/O and leave the result, connection and transaction unchanged, even on failure.

```c++
const auto rows = connection->execute(
   "SELECT id, name FROM users WHERE id = $1", id );

rows.expect_rows( 1 );
rows.expect_columns( 2 );

const auto name = rows[ 0 ].get< std::string >( 1 );
```

An update affecting three rows returns zero rows and zero columns unless it has a `RETURNING` clause.
With `RETURNING id`, the same update returns three rows and one column. Both results satisfy `expect_rows_affected( 3 )`.

During [streaming](Transaction.md#streaming-query-results), `expect_rows()` checks each individual result, including the final empty result.
Only use `expect_rows_affected()` where the [command completion tag](#non-query-results) supplies a count. Continue consuming the stream after a failed check or follow the usual recovery procedure.

**A failed assertion cannot undo an autocommitted statement.** To make the change conditional on the count, check it before committing an explicit transaction.
For example, an optimistic update can require exactly one matching document version.

```c++
const auto tr = connection->transaction();

try {
   tr->execute(
      "UPDATE documents "
      "SET content = $1, version = version + 1 "
      "WHERE id = $2 AND version = $3",
      content, id, version )
      .expect_rows_affected( 1 );
}
catch( const tao::pq::result_error& ) {
   tr->rollback();
   throw;
}

tr->commit();
```

<a id="copying-moving-and-assigning-results"></a>

## Copies, moves and assignment

A `tao::pq::result` owns a share of one PostgreSQL result.
You can keep the result after the transaction ends and the connection closes.
The last owner releases the native result automatically.

```c++
result( const result& ) noexcept = default;
result( result&& other ) noexcept;
auto operator=( const result& ) & noexcept -> result& = default;
auto operator=( result&& other ) & noexcept -> result&;
~result() = default;
```

Copying or moving a result shares the same `PGresult` without copying any rows.
The source remains fully usable after either operation, including through previously obtained views.
When streaming, [retaining a result](Performance.md#keeping-results-alive) keeps the entire chunk in memory.
Construction from another result, assignment and `std::swap` are non-throwing. Assignment requires a non-const lvalue destination.
Use `std::optional< tao::pq::result >` when you have no result yet. A result has no default constructor or equality comparison.

**Assignment invalidates views into the destination.** Swapping two results invalidates views into both. Self-copy and self-move assignment leave the result and its views unchanged.
These rules cover rows, slices, fields, iterators, [typed views that borrow the result](#typed-iteration), borrowed values such as `std::string_view` and `const char*`, and pointers returned by `underlying_raw_ptr()`.
Keep the result unchanged throughout iteration and conversion, including inside callbacks and custom traits that can access it through another reference.

To keep using the old data, copy the result **before** borrowing from it and take views from the retained copy.

```c++
auto current = connection->execute( "SELECT $1", "Ada" );
const auto previous = current;
const auto name = previous.as< std::string_view >();

current = connection->execute( "SELECT $1", "Grace" );
// name still refers to "Ada" through previous.
```

### Copying rows and fields

`row` and `field` are final, copyable views. Obtain them through result and row accessors or iterators.
Copying a view does not extend the lifetime of the data. Use `std::swap` to exchange two row views without throwing.
To add behavior, store a view as a member.

### Reading results across threads

After a synchronized handoff, several threads can read a completed result concurrently, even while another thread uses the connection.
Keep each result alive and unchanged while anyone reads it or uses its views. When passing a copy to a worker, take views from the worker's copy.

Copies share the same [native result](#native-result-access). Follow [libpq's threading rules➚](https://www.postgresql.org/docs/17/libpq-threading.html) and exclude all other access to that data during native mutation.
Synchronize any mutable state shared by custom conversions.

### Native result access

`underlying_raw_ptr()` borrows the native result from an lvalue. A const result gives read-only access.

```c++
[[nodiscard]] auto underlying_raw_ptr() & noexcept -> PGresult*;
[[nodiscard]] auto underlying_raw_ptr() const& noexcept
   -> const PGresult*;
auto underlying_raw_ptr() const&& -> const PGresult* = delete;
```

Keep the original result alive and unchanged. Never call `PQclear()` on the pointer or invalidate data shared with other results and views.

<a id="temporary-results-and-borrowing"></a>

## Borrowing and temporaries

You can use `operator[]` and `at()` on a temporary result to inspect a field or convert it to a [self-contained value](Result-Type-Conversion.md#self-contained-and-borrowed-results).

> [!WARNING]
> Finish using borrowed data within the same full expression. In the following declarations the temporary result is destroyed at the semicolon.

```c++
const auto name =
   connection->execute( "SELECT $1 AS name", "Ada" )
      .at( 0 ).at( "name" ).as< std::string >();

const bool matches =
   connection->execute( "SELECT $1", "Ada" )
      [ 0 ][ 0 ].view() == "Ada";

// These compile, but both would dangle after the semicolon.
// const auto row =
//    connection->execute( "SELECT $1", "Ada" )[ 0 ];
// const auto text =
//    connection->execute( "SELECT $1", "Ada" )
//       [ 0 ][ 0 ].view();
```

Saving a row, field, slice or string view does not extend the result's lifetime. To use one later, give the result a name.

```c++
const auto rows = connection->execute(
   "VALUES ($1), ($2)", "Ada", "Grace" );
const auto first = rows.at( 0 ).as< std::string_view >();
const auto names = rows.vector< std::string_view >();
```

The compiler rejects direct conversions such as `connection->execute( sql ).as< std::string_view >()`.
The same restriction covers borrowed elements in optionals, pairs, tuples, aggregates and containers, including map keys and values.
Once you select a row or field, its conversion methods cannot tell whether the result was a temporary.
Calling `get()`, `underlying_raw_ptr()` or any iterator accessor directly on a result requires an lvalue.
The same restrictions apply to `std::move( rows )`.

For [typed iteration](#typed-iteration), `connection->execute( sql ).iter<T>()` returns a view that keeps the result alive.
A range-based loop keeps the result alive through the loop. Copy any data you want to keep afterwards.

```c++
for( const auto row :
     connection->execute(
        "VALUES ($1), ($2)", "Ada", "Grace" ) ) {
   const auto name = row.as< std::string_view >();
   // Use name here.
}
```

Copies of a result share the underlying `PGresult`. Rows, fields and iterators refer to the specific C++ result object that produced them.
Keep that object alive and [unchanged](#copies-moves-and-assignment) even if another result shares its storage.
The compiler cannot detect all lifetime errors, such as returning a view into a local result from a function.

## Result Status

Use `status()` to distinguish a completed command from a batch of streamed rows or a pipeline marker.

```c++
[[nodiscard]] auto status() const noexcept -> result_status;
```

| `result_status` returned by `status()` | Meaning |
|---|---|
| `command_ok` | A command succeeded without returning rows. This includes a successful prepared statement description. |
| `tuples_ok` | A query completed, possibly with zero rows. In [streaming mode](Transaction.md#streaming-query-results), this is the final empty result. |
| `single_tuple` | One streamed row. Keep reading. |
| `tuples_chunk` | A batch of streamed rows. Keep reading even after a short batch. |
| `pipeline_sync` | Reading this result [consumed one marker](Pipeline.md#recognizing-command-completion). |
| `pipeline_aborted` | PostgreSQL skipped this command after an earlier failure. [Advance past the skipped command](Pipeline.md#worked-example) and continue through the next marker. |

The following statuses are handled before a result reaches the caller. Reading `status()` itself never throws.

- `empty_query` throws `tao::pq::error`.
- `bad_response`, `nonfatal_error` and `fatal_error` raise [exceptions](Error-Handling.md#sql-errors). Catch the exception when executing the command or reading its result.
- `copy_in` and `copy_out` start a [COPY transfer](Bulk-Transfer.md). Use a COPY writer or reader to handle the data.

### Formatting a result status

The [enum formatting helper](API.md#enum-output) in `tao::pq` returns a view of the enumerator name in static storage, or `"<unknown>"` for an unrecognized value.

```c++
[[nodiscard]] constexpr auto taopq_format_as(
   const result_status rs ) noexcept -> std::string_view;
```

## Non-Query Results

Read the command tag and affected row count for a query or other command.

```c++
[[nodiscard]] auto command_tag() const -> std::string;
[[nodiscard]] auto has_rows_affected() const noexcept -> bool;
[[nodiscard]] auto rows_affected() const -> std::size_t;
```

`command_tag()` copies the tag into an owning string, even on a temporary result.
For example, an update can return `"UPDATE 3"` as its tag, `result_status::command_ok` as its status and `3` from `rows_affected()`.

**Count availability.** Call `has_rows_affected()` before requesting a count that might be absent. It returns `true` even for a reported zero.
`rows_affected()` throws `std::logic_error` if the count is absent and `tao::pq::conversion_error` if it cannot be converted to `std::size_t`.
taoPQ parses the command count independently of `result_traits<std::size_t>`.
The result remains usable after a failed check or conversion.

When libpq supplies no tag, `command_tag()` returns an empty string. This occurs for pipeline synchronization points and can occur during [streaming](Transaction.md#streaming-query-results).
A partial final chunk can carry the tag while the following empty result has none. Always consume the stream through its final result, even if a chunk already has a tag.

## Query Results

[Query results➚](https://www.postgresql.org/docs/current/queries-overview.html) are immutable data sets that support repeated iteration and random access. [Assignment](#copies-moves-and-assignment) replaces which data set the C++ object represents.

### Basics

`size()` counts rows and `columns()` counts columns. `empty()` tests whether `size() == 0`.
For example, `SELECT FROM generate_series(1, 3)` produces three rows with no columns.

```c++
[[nodiscard]] auto size() const noexcept -> std::size_t;
[[nodiscard]] auto empty() const noexcept -> bool;
[[nodiscard]] auto columns() const noexcept -> std::size_t;
```

All rows share the same column metadata. See [column names](#column-names) and [NULL and text access](#null-and-text-access).

#### Column names

Both `result` and `row` provide these lookups.

```c++
[[nodiscard]] auto name( const std::size_t column ) const
   -> std::string;

template< text_type T >
[[nodiscard]] auto index( T&& in_name ) const -> std::size_t;
```

`name(i)` returns an owning `std::string`. `index(name)` returns the first matching zero-based index as `std::size_t`.
On a slice, both functions use positions relative to the slice. `index()` searches only that slice. These lookups and named `row::at` and `row::operator[]` use libpq identifier rules.
The lookup borrows its [text argument](Statement.md#text-arguments) only for the call. Unquoted names fold to lower case. Include double quotes in the lookup string to preserve case.
Invalid text throws `std::invalid_argument`. A missing name or a column index outside the result or slice throws `std::out_of_range`.

**A returned name might need quoting for lookup.** These lookups select different columns.

```c++
const auto rows = connection->execute(
   R"(SELECT $1 AS a, $2 AS B, $3 AS "C", $4 AS "A")",
   1, 2, 3, 4 );
const auto row = rows.at( 0 );
const auto first = row.index( "A" );     // 0
const auto last = row.index( "\"A\"" );  // 3
// row.index( row.name( 3 ) ) also returns 0.
```

Use distinct, lower-case aliases or keep numeric indices when selecting columns programmatically.

#### NULL and text access

Use zero-based row and column indices. `is_null()` tests for SQL NULL. `get()` borrows zero-terminated text from an lvalue result.

```c++
[[nodiscard]] auto is_null(
   const std::size_t row,
   const std::size_t column ) const
   -> bool;
[[nodiscard]] auto get(
   const std::size_t row,
   const std::size_t column ) const&
   -> const char*;
auto get( std::size_t, std::size_t ) const&&
   -> const char* = delete;
```

**Exceptions.** Both functions throw `std::out_of_range` for an invalid index. `get()` throws `tao::pq::conversion_error` for SQL NULL.
Keep the [result alive and unchanged](#borrowing-and-temporaries) while using the pointer.

### Row Access

Access a row of a `tao::pq::result` by its zero-based index.

<details class="custom-block details">
<summary><code>result.at(index), result[index] → row</code></summary>

```c++
[[nodiscard]] auto at( const std::size_t row ) const&
   -> pq::row;

[[nodiscard]] auto operator[](
   const std::size_t row ) const& noexcept;
```

</details>

**By position.** `result.at(index)` throws `std::out_of_range` if `index >= result.size()`.
`result[index]` is `noexcept` and requires `index < result.size()`. It skips the bounds check.

Both functions return a `tao::pq::row` by value. Keep the result alive and unchanged while using the row.
See [invalidation rules](#copies-moves-and-assignment) and [temporary results](#borrowing-and-temporaries).

**Exception safety.** `at()` provides the strong exception guarantee. The result and existing views remain unchanged on failure.

For iteration, see [ranges and views](#ranges-and-views).

### Field Access

Use `row` to select fields by position or name. Column numbers start at zero within the current row or slice.
Each field and slice borrows the original result. Keep that result alive and unchanged. The source row can be temporary.
Failed lookups leave the result and views unchanged.

#### Slicing a row

```c++
[[nodiscard]] auto slice(
   const std::size_t offset,
   const std::size_t in_columns ) const
   -> row;
[[nodiscard]] auto columns() const noexcept -> std::size_t;
```

`columns()` returns the width of the current view. `slice(offset, in_columns)` returns a view of `in_columns` consecutive columns starting at `offset`.
A zero width throws `std::invalid_argument`. A nonempty range outside the view throws `std::out_of_range`.
Use [`name()` and `index()`](#column-names) to look up columns within a slice.

#### Selecting a field

<details class="custom-block details">
<summary><code>row.at(column), row[column] → field</code></summary>

```c++
[[nodiscard]] auto at( const std::size_t column ) const -> field;
[[nodiscard]] auto operator[](
   const std::size_t column ) const noexcept
   -> field;

template< text_type T >
[[nodiscard]] auto at( T&& in_name ) const -> field;

template< text_type T >
[[nodiscard]] auto operator[]( T&& in_name ) const -> field;
```

</details>

**By position.** `row.at(column)` throws `std::out_of_range` if `column >= row.columns()`.
For a numeric column, `row[column]` is `noexcept` and requires `column < row.columns()`. It skips the bounds check.

**By name.** `row.at(name)` and `row[name]` accept `text_type` arguments and use [`index()`](#column-names), including its quoting and validation rules.
Invalid text throws `std::invalid_argument`. A missing name throws `std::out_of_range`.

#### Reading a column directly

```c++
[[nodiscard]] auto is_null( const std::size_t column ) const
   -> bool;
[[nodiscard]] auto get( const std::size_t column ) const
   -> const char*;
```

`is_null()` tests for SQL NULL. `get()` borrows zero-terminated text from the result and throws `tao::pq::conversion_error` for SQL NULL.
Both throw `std::out_of_range` for an invalid column. For typed values, see [`get<T>()` and `optional<T>()`](#row-data-conversion).
Use [field iterators](#row-and-field-iterators) to visit all columns.

### Fields

A `tao::pq::field` identifies a single column in a row or slice.

```c++
[[nodiscard]] auto name() const -> std::string;
[[nodiscard]] auto index() const noexcept -> std::size_t;

[[nodiscard]] auto is_null() const -> bool;
[[nodiscard]] auto operator==( null_t ) const;
```

`name()` returns an owning string. `index()` returns the zero-based position within the row or slice.
`is_null()` and comparison with `tao::pq::null` both return `bool` and test for SQL NULL without converting the value.

The SQL NULL sentinel `tao::pq::null` has type `const tao::pq::null_t`. Both result and COPY fields support the following comparisons.
C++ supplies the reversed and negated forms from the member `operator==`.

```c++
field == tao::pq::null
tao::pq::null == field
field != tao::pq::null
tao::pq::null != field
```

A field also exposes [column metadata](#column-metadata) and the raw text returned by libpq.

```c++
[[nodiscard]] auto size() const -> std::size_t;
[[nodiscard]] auto view() const -> std::string_view;
[[nodiscard]] auto get() const -> const char*;
```

`size()` counts bytes excluding the terminating NUL. For `bytea` it measures the returned text representation before decoding.
Both SQL NULL and empty text have size zero. Use `is_null()` to distinguish them. For SQL NULL, `view()` and `get()` throw `tao::pq::conversion_error`.

`view()` and `as<std::string_view>()` both use the length supplied by libpq and borrow the same storage as `get()`.
Keep the [result alive](#borrowing-and-temporaries) while using any of these values. The row and field objects can be temporary.

```c++
const auto rows = connection->execute( "SELECT $1", "Ada" );
const auto name = rows[ 0 ][ 0 ].view();  // Borrows rows.
```

## Field Data Conversion

Convert a single field, including a field selected from a temporary row.

<details class="custom-block details">
<summary><code>field.as&lt;T&gt;() → T</code></summary>

```c++
template< result_type T >
   requires( result_traits_size< T > == 1 )
[[nodiscard]] auto as() const -> T;
```

</details>

<details class="custom-block details">
<summary><code>field.optional&lt;T&gt;() → std::optional&lt;T&gt;</code></summary>

```c++
template< internal::optional_field_for< row > T >
[[nodiscard]] auto optional() const;
```

</details>

`field::as<T>()` requires a [query result conversion](Result-Type-Conversion.md#checking-conversion-support) that consumes one column.
Examples include `std::string`, `int` and borrowed `const char*`.
`field.optional<T>()` calls `field.as<std::optional<T>>()`. It requires a valid optional conversion for this source and **both `T` and `std::optional<T>` must consume one column**.
A custom optional that consumes two columns can work on a row while the field overload is unavailable.

With the built-in optional conversion, SQL NULL gives `std::nullopt`. A malformed non-null value still fails.
The [optional result requirements](Result-Type-Conversion.md#optional-result-requirements) apply to both fields and rows.

<a id="conversion-failures-and-borrowing"></a>

### Errors and borrowing

For field and row conversions, an unrepresentable built-in value or an unexpected SQL NULL throws [`tao::pq::conversion_error`](Result-Type-Conversion.md#conversion-errors).
[Custom conversion exceptions](Result-Type-Conversion.md#errors-in-custom-conversions) propagate unchanged.
The result remains available for inspection or another conversion.

Keep the [original result alive and unchanged](#borrowing-and-temporaries) for any value that borrows its data.
A row or field cannot detect whether it came from a temporary result.

## Row Data Conversion

Choose `as<T>()` for the entire row or slice and `get<T>(column)` for a value starting at a specific column.
Both use the registered [conversion traits](Result-Type-Conversion.md#checking-conversion-support).

<details class="custom-block details">
<summary><code>row.as&lt;T&gt;(), row.get&lt;T&gt;(column) → T</code></summary>

```c++
template< result_type T >
[[nodiscard]] auto as() const -> T;

template< result_type_direct T >
[[nodiscard]] auto get( const std::size_t column ) const -> T;

template< result_type_composite T >
[[nodiscard]] auto get( const std::size_t column ) const -> T;
```

</details>

**Column checks.** `as<T>()` throws `tao::pq::result_error` unless the view has exactly `result_traits_size<T>` columns.
`get<T>(column)` throws `std::out_of_range` if the required columns do not fit starting at that zero-based position.
A [direct conversion](Result-Type-Conversion.md#direct-and-row-conversions) reads one field. A composite conversion receives a slice of the required width.

**Conversion failures.** The [same exceptions and borrowing rules](#errors-and-borrowing) apply to rows and fields.
For built-in conversion failures, [diagnostics](Result-Type-Conversion.md#diagnostic-fields) identify the column in the full row, even for a slice.

### Optional values in a row

<details class="custom-block details">
<summary><code>row.optional&lt;T&gt;(), row.optional&lt;T&gt;(column) → std::optional&lt;T&gt;</code></summary>

```c++
template< internal::optional_result_for< row > T >
[[nodiscard]] auto optional() const;

template< internal::optional_result_for< row > T >
[[nodiscard]] auto optional( const std::size_t column ) const;
```

</details>

Without a column, the call is equivalent to `as<std::optional<T>>()`.
With a column, it is equivalent to `get<std::optional<T>>(column)`. The same bounds and conversion errors apply.

Both `T` and `std::optional<T>` must support query row conversion, subject to the [optional reference requirements](Result-Type-Conversion.md#optional-result-requirements).
The registered optional conversion determines how many columns to read. The built-in conversion returns `std::nullopt` when all of those columns are NULL.
[`result.optional<T>()`](#expected-rows-and-columns) tests whether a row exists and constructs the optional from a converted `T`.

<a id="pairs-tuples-and-aggregates"></a>

### Composite values

<details class="custom-block details">
<summary><code>row.pair&lt;T, U&gt;() → std::pair&lt;T, U&gt;</code></summary>

```c++
template< internal::result_element T, internal::result_element U >
   requires result_type< std::pair< T, U > >
[[nodiscard]] auto pair() const;
```

</details>

<details class="custom-block details">
<summary><code>row.tuple&lt;Ts...&gt;() → std::tuple&lt;Ts...&gt;</code></summary>

```c++
template< internal::result_element... Ts >
   requires result_type< std::tuple< Ts... > >
[[nodiscard]] auto tuple() const;
```

</details>

`pair<T, U>()` and `tuple<Ts...>()` return the corresponding `std::pair` or `std::tuple` by value.
The [element and wrapper constraints](#pairs-and-tuples) also apply here. The built-in tuple conversion requires at least one element.
A value that cannot be copied or moved can still work with `as<T>()` even when it cannot be stored in a wrapper.

Both helpers use `as<T>()` for the target type, including its width check, exceptions and borrowing rules.
For a [registered aggregate](Aggregate-Support.md#reading-an-aggregate), use `row.as<T>()` directly.

## Container conversions

Choose a container according to how you want to handle row order and duplicates.
Each call converts every row to the container's `value_type`.

| Call | Returns | Order and duplicates |
|---|---|---|
| [`vector<T>()`](#vector-and-map) | `std::vector<T>` | Preserves row order and duplicates. |
| [`map<K, V>()`](#vector-and-map) | `std::map<K, V>` | Sorts by key and keeps the first row for each equivalent key. |
| [`as_container<C>()`](#as_container) | `C` | Follows the container's [insertion rules](#insertion-requirements). |

**Duplicate keys.** If the choice of value matters, use `ORDER BY` with a tie-breaker to determine which row comes first.
Use `as_container<std::multimap<K, V>>()` to keep all entries.

For example, collect names by ID from a `users` table with an integer primary key `id` and a non-null text column `name`.
Include `<map>` and `<string>`.

```c++
const auto rows = connection->execute(
   "SELECT id, name FROM users" );
const auto users = rows.map< int, std::string >();
```

To filter or transform rows before storing them, see [collecting a view with `std::ranges::to`](#stdrangesto).

<a id="collecting-into-a-container"></a>

### as_container()

<details class="custom-block details">
<summary><code>result.as_container&lt;C&gt;() → C</code></summary>

```c++
template< typename T >
   requires internal::result_container< T, row >
[[nodiscard]] auto as_container() const& -> T;

template< typename T >
   requires( !self_contained_result_type<
                typename T::value_type > )
auto as_container() const&& = delete;
```

</details>

**Requirements.** `as_container()`, `vector()` and `map()` require a [container that supports insertion](#insertion-requirements) and a `value_type` that supports query row conversion.
For an rvalue result, the entire `value_type` must be [self-contained](Result-Type-Conversion.md#self-contained-and-borrowed-results).

**Ownership.** You own the returned container. For borrowed elements, keep the original result alive and unchanged.

**Exceptions.** A column count mismatch throws `tao::pq::result_error` before container construction, even for zero rows.
[Row conversion failures](#errors-and-borrowing) and exceptions from container construction, reservation, insertion or return propagate.

**Exception safety.** No partial container is returned. The original result and its views remain unchanged.
Side effects of custom conversions, allocators and container operations are not rolled back.

<a id="vector-and-map-shortcuts"></a>

### vector() and map()

<details class="custom-block details">
<summary><code>result.vector&lt;T&gt;() → std::vector&lt;T&gt;</code></summary>

```c++
template< internal::vector_element T, typename... Ts >
   requires internal::result_container<
      std::vector< T, Ts... >, row >
[[nodiscard]] auto vector() const& -> std::vector< T, Ts... >;

template< internal::vector_element T, typename... Ts >
   requires( !self_contained_result_type< T > )
auto vector() const&& = delete;
```

</details>

<details class="custom-block details">
<summary><code>result.map&lt;K, V&gt;() → std::map&lt;K, V&gt;</code></summary>

```c++
template<
   internal::container_object K,
   internal::mapped_element V,
   typename... Ts >
   requires internal::result_container<
      std::map< K, V, Ts... >, row >
[[nodiscard]] auto map() const& -> std::map< K, V, Ts... >;

template<
   internal::container_object K,
   internal::mapped_element V,
   typename... Ts >
   requires( !self_contained_result_type<
                typename std::map< K, V, Ts... >::value_type > )
auto map() const&& = delete;
```

</details>

`vector<T>()` and `map<K, V>()` forward all template arguments to the corresponding standard container, including custom comparators and allocators where applicable.
Both follow the [same ownership and failure rules](#as_container) as `as_container<C>()`.

The shortcuts check the element, key and mapped types before instantiating the standard container.

* `vector<T>()` requires a complete, non-abstract object type without top-level `const` or `volatile`. For example, `rows.vector< const char* >()` can borrow text from a [named result](#borrowing-and-temporaries).
* `map<K, V>()` requires complete, non-abstract object types for `K` and `V`. A custom conversion for the entire `std::pair< const K, V >` also allows a reference as `V`.
  The [built-in pair conversion](Result-Type-Conversion.md#stdpair-t-u-) rejects references. A custom conversion can supply the pair even when the key or mapped value has no separate conversion.

### Insertion requirements

The container must be default-initializable and move-constructible. For ordinary results, taoPQ calls `reserve()` with the row count when available.
For each row, taoPQ passes the freshly converted value directly to the container.

* For `std::vector` and `std::deque`, including those with custom allocators, taoPQ calls `c.push_back( value )`. This preserves row order and duplicates.
  Elements need not be assignable. For example, you can collect `std::pair< const int, std::string >` or a [registered aggregate](Aggregate-Support.md#requirements) with a const member.
* All other containers must support `c.insert( c.end(), value )`. taoPQ calls `insert()` even when the container also has `push_back()`. It ignores the return value of `insert()`.

`std::array` has no insertion operation and `std::forward_list` uses `insert_after()`, so neither is supported.

For `std::vector`, `std::deque`, `std::list` and the standard set and map families (including unordered and multi variants) with `std::allocator`, taoPQ checks that `C::value_type` can be constructed from an rvalue of that type.
This allows an explicit move constructor or a copy constructor when overload resolution selects it.
For a map, the check applies to `std::pair< const K, V >`. A move-only key can prevent insertion even when a row can initialize the pair.
Use `row.as<T>()` or [`iter<T>()`](#typed-iteration) to read immovable values directly.

A custom container can consume the converted value directly, and a different allocator can supply its own construction rules.
Your container and element types must meet any requirements inside the implementation of the operations, including allocator construction, comparison and hashing.
The constraints cannot verify all of these requirements.

<a id="checking-container-support-in-generic-code"></a>

### Container support

In generic code, use a dependent `requires` expression to check whether a shortcut accepts an element type.
When using `as_container<C>()` directly, supply a valid container type. Invalid allocator or comparator arguments can still cause compilation errors with either API.

```c++
#include <array>
#include <deque>

template< typename T >
concept query_vector =
   requires( const tao::pq::result& rows ) {
      rows.vector< T >();
   };

static_assert( query_vector< int > );
static_assert( !query_vector< const int > );
static_assert( !query_vector< int& > );

template< typename C >
concept query_container =
   requires( const tao::pq::result& rows ) {
      rows.as_container< C >();
   };

static_assert( query_container< std::deque< int > > );
static_assert( !query_container< std::array< int, 3 > > );
```

## Ranges and views

Include `<ranges>` for standard view adaptors and `<algorithm>` for range algorithms.
Choose a range according to what you want to traverse and how long you need the data.

| Range | Traversal | What must stay valid |
|---|---|---|
| `result` | Rows in any order | Keep the result alive and unchanged. |
| `row` or a slice | Fields in any order | Keep the result alive and unchanged. Field iterators can outlive the row or slice. |
| [`result::iter<T...>()`](#typed-iteration) | Any order, lazy conversion | Iterators need the typed view. If the view borrows a result, keep that result alive and unchanged too. |
| [`table_reader`](Bulk-Transfer.md#range-adaptors-and-copy-consumption) | Single pass over COPY rows | Keep the reader alive. Starting or advancing iteration can block and invalidates the previous row. |
| [`table_reader::iter<T...>()`](Bulk-Transfer.md#typed-copy-iteration) | Single pass, lazy conversion | Keep the reader and typed view alive for iterators. Finish using [borrowed values](Bulk-Transfer.md#keeping-data-across-reads) before the next read. |
| [`table_row`](Bulk-Transfer.md#what-invalidates-borrowed-data) or a slice | Current COPY fields in any order | Finish using fields, iterators and borrowed values before the next read, cancellation or reader destruction. |

Adapting a result with `std::views::take` or `std::views::drop` only selects among rows already received.
Use SQL to limit how many rows PostgreSQL sends. For incremental retrieval, use [single-row or chunked mode](Transaction.md#streaming-query-results).

### Row and field iterators

Use a `result` to iterate over rows and a `row` or slice to iterate over fields.
Both ranges are read-only and sized. Keep the original result alive and unchanged.

| Property | `result` | `row` or slice |
|---|---|---|
| `value_type` and dereference result | `row` by value | `field` by value |
| Direct iterator access on a temporary | No | Yes |

Both iterators model `std::random_access_iterator` in C++23. Their legacy `iterator_category` is `std::input_iterator_tag` because dereferencing yields a value.

A [range-based loop](#borrowing-and-temporaries) can extend a temporary result's lifetime through the loop.
Field iterators retain their own copy of the row coordinates and can outlive the row or slice.

**Accessors.** `begin()`, `end()`, `cbegin()` and `cend()` return `const_iterator`.
`rbegin()`, `rend()`, `crbegin()` and `crend()` return `const_reverse_iterator`.
All eight are `noexcept`. See the declarations for [result iterators](#iterating-over-rows) and [field iterators](#iterating-over-fields).
In each direction the end iterator marks the past-the-end position. Begin and end compare equal for an empty range.

**Aliases.** For `result`, `row` and [`table_row`](Bulk-Transfer.md), `iterator` aliases `const_iterator` and `reverse_iterator` aliases `const_reverse_iterator`.
Both `reference` and `const_reference` name `value_type`.
For `result` and `row`, `size_type` is `std::size_t` and `difference_type` is `std::ptrdiff_t`.

#### Iterator behavior

**Preconditions.** Compare or subtract iterators from the same range. Stay within the range or its past-the-end position.
Dereference only positions that refer to elements.

**Cost and exceptions.** Comparing, subtracting, advancing, indexing and dereferencing these iterators take constant time and do not throw.
They do not allocate, copy database values or increment reference counts.

**Reverse traversal.** Use `rbegin()` and `rend()` to traverse rows or fields in reverse order.
If the result has at least one row and its first column is convertible to `int`, `result.rbegin()->get< int >( 0 )` reads that column from the last row.
Reverse iterators support constant-time indexing. Their `base()` returns the forward iterator immediately after the referenced element.
Prefer the member functions for reverse traversal. On older libc++ versions, `std::reverse_iterator` can access the wrong element through `operator->` for iterators that return views by value.

Both `row` and `table_row` model `std::ranges::view` and `std::ranges::borrowed_range`.
Here `borrowed_range` means iterators can outlive the row object. It does not extend the lifetime of the underlying storage.
Range adaptors can copy the row coordinates, and algorithms such as `std::ranges::find_if` can return a field iterator from a temporary slice.

```c++
const auto it = std::ranges::find_if(
   row.slice( 1, 3 ),
   []( const auto& field ) { return field.is_null(); } );
```

**Lifetime.** Destroying or reassigning a row or slice leaves existing fields and field iterators valid while the original result stays alive and unchanged. A field's `index()` stays relative to the view that produced it.

```c++
const auto result = connection->execute(
   "VALUES ($1, $2), ($3, $4)", 1, 2, 3, 4 );

auto it = result.begin();
const auto first = *it;

++it;

const auto a = first.get< int >( 0 );  // 1
const auto b = it->get< int >( 0 );     // 3
const auto last = result.end()[ -1 ];  // the second row
```

`*it` and `it[n]` return views by value. Use `const auto` in loops. A non-const lvalue reference (`auto&`) cannot bind to the temporary view.
Advancing the iterator leaves the saved view unchanged. The view still borrows its data from the result.
`it->member` uses a temporary proxy valid through the full expression.

Use `std::ranges::distance` or subtract iterators for constant-time distances, and use `std::ranges::prev` for backward traversal.

#### Iterating over rows

All eight `result` accessors require an lvalue. The rvalue overloads are deleted.

<details class="custom-block details">
<summary><code>result.begin(), result.end() → const_iterator</code></summary>

```c++
[[nodiscard]] auto begin() const& noexcept -> const_iterator;
[[nodiscard]] auto end() const& noexcept -> const_iterator;
[[nodiscard]] auto cbegin() const& noexcept;
[[nodiscard]] auto cend() const& noexcept;

[[nodiscard]] auto rbegin() const& noexcept
   -> const_reverse_iterator;
[[nodiscard]] auto rend() const& noexcept
   -> const_reverse_iterator;
[[nodiscard]] auto crbegin() const& noexcept;
[[nodiscard]] auto crend() const& noexcept;

auto begin() const&& -> const_iterator = delete;
auto end() const&& -> const_iterator = delete;
auto cbegin() const&& -> const_iterator = delete;
auto cend() const&& -> const_iterator = delete;
auto rbegin() const&& -> const_reverse_iterator = delete;
auto rend() const&& -> const_reverse_iterator = delete;
auto crbegin() const&& -> const_reverse_iterator = delete;
auto crend() const&& -> const_reverse_iterator = delete;
```

</details>

#### Iterating over fields

The `row` accessors also accept temporary rows and slices.

<details class="custom-block details">
<summary><code>row.begin(), row.end() → const_iterator</code></summary>

```c++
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

### Typed iteration

Use `iter<T>()` to convert each row to `T` on demand. With two or more types, `iter<T, U, ...>()` is shorthand for `iter<std::tuple<T, U, ...>>()`.
To receive rows before the whole query result arrives, [choose an incremental retrieval method](Performance.md#retrieval).

<details class="custom-block details">
<summary><code>result.iter&lt;T&gt;() → view of T</code></summary>

```c++
template< result_type T >
[[nodiscard]] auto iter() const&;

template< result_type T >
[[nodiscard]] auto iter() &&;

template<
   internal::result_element T,
   internal::result_element U,
   internal::result_element... Ts >
   requires result_type< std::tuple< T, U, Ts... > >
[[nodiscard]] auto iter() const&;

template<
   internal::result_element T,
   internal::result_element U,
   internal::result_element... Ts >
   requires result_type< std::tuple< T, U, Ts... > >
[[nodiscard]] auto iter() &&;

template< typename T, typename... Ts >
auto iter() const&& = delete;
```

</details>

All overloads return a sized, common, random-access `std::ranges::transform_view` that supports const iteration.
For one type, `T` must satisfy `result_type`. The multi-type overloads have the same [element and tuple requirements](#pairs-and-tuples) as `tuple<Ts...>()`.

**Ownership.** The result expression determines what the view keeps alive.

| Call | View |
|---|---|
| `rows.iter<T>()` | Copyable. Borrows the lvalue result, which must stay alive and unchanged. |
| `connection->execute( sql ).iter<T>()` or `std::move( rows ).iter<T>()` | Move-only. Owns a result without copying the rows. Requires a non-const rvalue. |

[Keep the view alive and unchanged](#keeping-iterators-valid) while using its iterators or any values that borrow from a result it owns.
For example, saving just the string view from `connection->execute( sql ).iter< std::string_view >().front()` leaves it dangling.

| Operation | Work | Possible failure |
|---|---|---|
| `iter<T>()` | Checks the column count, even for zero rows | `tao::pq::result_error` for a mismatch |
| `begin()`, `end()`, `size()` or advancing | No value conversion | None |
| Read an element | Converts one row on each dereference or index access | [`tao::pq::conversion_error`](Result-Type-Conversion.md#find-the-failing-row) or a propagated exception |

**Exception safety.** Exceptions from custom conversions propagate unchanged. The result remains usable after a failed check or conversion. A failed dereference does not advance the iterator.

#### Converting rows on demand

For example, `rows.iter< const int, std::string >()` yields `std::tuple< const int, std::string >` values.
Use `iter<int>()` for integers or `iter<std::tuple<const int>>()` for one-element tuples with a const member.
For a blocking COPY stream, [`table_reader::iter()`](Bulk-Transfer.md#typed-copy-iteration) uses the same syntax. Starting or advancing that view reads from the stream and can block.

```c++
const auto users = connection->execute(
   "SELECT id, name, age FROM users ORDER BY id" )
   .iter< int, std::string_view, std::optional< int > >();

for( const auto [ id, name, age ] : users ) {
   // Use id, name and age here.
}
```

Dereferencing and indexing return exactly what [`row::as<T>()`](#row-data-conversion) returns, including references and top-level `const` or `volatile` on class values.
You can use a scalar, a pair, a tuple, an enabled aggregate or a type with custom [result traits](Result-Type-Conversion.md).
Each type can consume multiple columns. For example, if `user` consumes the first two columns, `rows.iter< user, std::optional< int > >()` produces a tuple containing a user and their optional age.

#### Limiting results in SQL

If you only need the ten highest IDs, let PostgreSQL sort and limit the result before transferring rows.
These examples assume `users.id` is an integer primary key and `process_id()` handles one ID.

```c++
const auto rows = connection->execute(
   "SELECT id FROM users ORDER BY id DESC LIMIT $1",
   10 );

for( const int id : rows.iter< int >() ) {
   process_id( id );
}
```

#### Selecting rows from an existing result

If another operation already needs **all** IDs in ascending order, reuse that result instead of running a second query.
The following adaptors limit conversions. The full result has already crossed the network and stays in memory.

```c++
// rows comes from SELECT id FROM users ORDER BY id.
const auto ids = rows.iter< int >();
const auto latest = ids
   | std::views::reverse
   | std::views::take( 10 );

for( const int id : latest ) {
   process_id( id );
}
```

If `ids` owns its result, pipe the temporary view directly into the adaptors or declare `ids` without `const` and use `std::move( ids ) | std::views::reverse | std::views::take( 10 )`.

#### Keeping iterators valid

A range-based loop keeps a temporary view alive through the loop. If you save an iterator, give the view a name too.

```c++
const auto rows = connection->execute( "SELECT $1", 42 );
const auto ids = rows.iter< int >();
auto it = ids.begin();  // Keep ids and rows alive.

// The temporary view would expire here.
// auto bad = rows.iter< int >().begin();
```

#### Skipping conversions

Skipping rows by position can avoid a conversion entirely. A filter on converted values must dereference the view to test each candidate and can convert a matching row again when you read it.

```c++
const auto rows = connection->execute(
   "VALUES ($1), ($2), ($3)", "1", "reject", "3" );
const auto numbers = rows.iter< int >();
const auto last = numbers | std::views::drop( 2 );

const int three = last.front();   // Skips "reject".
const int one = numbers.front();  // Still starts at 1.
```

Use [`vector<T>()`](#container-conversions) to convert and store all values at once. Choose an owning type such as `std::string` if the values must outlive the result.

#### Custom conversions returning references

If you register a [reference result type](Result-Type-Conversion.md#references-in-result-types), both `result::iter<T>()` and [`table_reader::iter<T>()`](Bulk-Transfer.md#typed-copy-iteration) yield the original reference.
For example, suppose `tao::pq::result_traits<const widget&>` uses the ID in each row to look up a widget in an application registry.
Keep the referenced widgets alive at stable addresses while using the references. This example uses `<concepts>`, `<ranges>` and `<iostream>`.

```c++
const auto widgets = rows.iter< const widget& >();
static_assert(
   std::same_as<
      std::ranges::range_reference_t< decltype( widgets ) >,
      const widget& > );
static_assert(
   std::same_as<
      std::ranges::range_value_t< decltype( widgets ) >,
      widget > );

for( const auto& item : widgets ) {
   std::cout << item.name << '\n';
}
```

<a id="collecting-a-view-with-stdrangesto"></a>

### `std::ranges::to`

Use C++23 `std::ranges::to` to collect the output of a range pipeline. Include `<ranges>` and `<vector>`.
Check for `__cpp_lib_ranges_to_container >= 202202L` in `<version>` if you support multiple standard libraries.

For example, select the even IDs from a result you already have.

```c++
const auto rows = connection->execute(
   "SELECT generate_series(1, $1) ORDER BY 1", 6 );

const auto ids = rows.iter< int >()
   | std::views::filter( []( int id ) {
      return ( id % 2 ) == 0;
   } )
   | std::ranges::to< std::vector >();  // { 2, 4, 6 }
```

`iter<int>()` checks the column count immediately. `std::ranges::to` traverses the view and builds a `std::vector<int>`.
The vector owns its integers. Collecting `std::string_view` values instead would still [borrow the result](#ranges-and-views).
For [COPY streams](Bulk-Transfer.md#range-adaptors-and-copy-consumption), borrowed values expire as the reader advances.

If your standard library lacks `std::ranges::to`, iterate over the filtered view and call `push_back()` for each ID.
To collect every ID directly, use `rows.vector<int>()`.

<a id="prepared-statement-parameters"></a>

## Statement parameters

On a result from [`connection::describe()`](Prepared-Statements.md#describing-prepared-statements), `parameters()` returns the number of input parameters.

```c++
[[nodiscard]] auto parameters() const noexcept -> std::size_t;
[[nodiscard]] auto parameter_type( std::size_t parameter ) const
   -> oid;
```

`parameter_type(i)` returns the [PostgreSQL type OID](#postgresql-type-oids) resolved by the server, including types inferred from the SQL and user-defined types.
Indices start at zero, so `parameter_type(0)` describes `$1`. An index greater than or equal to `parameters()` throws `std::out_of_range`.

A successful description has status `result_status::command_ok`, size zero and no affected row count.
Use [column metadata](#column-metadata) to inspect the expected output independently of the input parameters.
On ordinary execution results, `parameters()` returns zero even if the command used parameters. Only a description supplies input metadata.

## Column Metadata

Inspect [libpq column metadata](https://www.postgresql.org/docs/17/libpq-exec.html#LIBPQ-EXEC-SELECT-INFO) directly on a result, even when it has no rows.
The same accessors work on rows and fields. They return values, perform no catalog queries and do not affect type conversion.

**On `result` and `row`**, pass a zero-based column index.

```c++
[[nodiscard]] auto type( std::size_t column ) const -> oid;
[[nodiscard]] auto type_modifier( std::size_t column ) const -> int;
[[nodiscard]] auto table( std::size_t column ) const -> oid;
[[nodiscard]] auto table_column( std::size_t column ) const -> int;
```

**On `field`**, the view already identifies the column.

```c++
[[nodiscard]] auto type() const -> oid;
[[nodiscard]] auto type_modifier() const -> int;
[[nodiscard]] auto table() const -> oid;
[[nodiscard]] auto table_column() const -> int;
```

| Accessor | Returns | Meaning |
|---|---|---|
| `type` | `tao::pq::oid` | PostgreSQL type OID, including for SQL NULL |
| `type_modifier` | `int` | Raw type-specific modifier, or `-1` when unavailable |
| `table` | `tao::pq::oid` | Originating table OID, or `tao::pq::oid::invalid` when unavailable |
| `table_column` | `int` | PostgreSQL attribute number in that table, or `0` when unavailable |

A slice uses relative indices. An invalid index throws `std::out_of_range` and leaves the result and views unchanged.
Ordinary table attribute numbers start at one and can have gaps after columns are dropped. Aliasing a table column changes its result name but preserves its origin. Computed expressions generally have no reported origin.

```c++
const auto rows = connection->execute(
   "SELECT name AS alias, upper(name) "
   "FROM users WHERE FALSE" );

const auto source = rows.table( 0 );  // Refers to users.
const auto derived = rows.table( 1 );  // oid::invalid
```

## PostgreSQL Type OIDs

`tao::pq::oid` represents a PostgreSQL object identifier. Compare the value returned by `type()` with the built-in type names in [`oid.hpp`](../include/tao/pq/oid.hpp).
The same C++ type also represents table and [large object](Large-Object.md) identifiers. Only interpret the named type constants when inspecting a type OID.
`oid::invalid` is zero. `oid::oid` identifies PostgreSQL's SQL type `oid`.
You can [bind an identifier](Parameter-Type-Conversion.md#object-identifier-parameters) and [read it back](Result-Type-Conversion.md#object-identifier-results) directly, including identifiers without a named constant.

```c++
const auto rows = connection->execute(
   "SELECT $1::int[]", std::vector{ 1, 2, 3 } );

if( rows.type( 0 ) == tao::pq::oid::int4_array ) {
   const auto values = rows.as< std::vector< int > >();
}
```

### Formatting an OID

The [enum formatting helper](API.md#enum-output) in `tao::pq` returns the underlying libpq `Oid` by value.

```c++
[[nodiscard]] constexpr auto taopq_format_as(
   const oid value ) noexcept -> Oid;
```

Stream insertion, `std::format` and `std::format_to` format an OID as an unsigned integer, with decimal output by default.
An OID alone cannot tell you whether it identifies a type, a table or a large object. Formatting preserves the numeric value in every case and performs no catalog lookup.
Include `<tao/pq/oid.hpp>` or `<tao/pq.hpp>` to use standard integer format specifications and stream manipulators.

### Built-in type names

Use `builtin_type_name()` when you know an OID identifies a type, for example when inspecting `field.type()`.
It is available in `<tao/pq/oid.hpp>` and `<tao/pq.hpp>`.

```c++
[[nodiscard]] constexpr auto tao::pq::builtin_type_name(
   const tao::pq::oid type ) noexcept
   -> std::string_view;
```

For each built-in type listed below, the function returns the exact [`pg_catalog.pg_type.typname`](https://www.postgresql.org/docs/current/catalog-pg-type.html).
For example, SQL `integer` maps to `int4`, `character(n)` to `bpchar` and `timestamp with time zone` to `timestamptz`.
The C++ enumerator `boolean` maps to `bool`. Array names have a leading underscore.

```c++
using tao::pq::oid;
static_assert(
   tao::pq::builtin_type_name( oid::boolean )
   == "bool" );
static_assert(
   tao::pq::builtin_type_name( oid::int4_array )
   == "_int4" );

const auto type = field.type();
const auto name = tao::pq::builtin_type_name( type );
const auto label = name.empty()
   ? std::format( "{}", type )
   : std::format( "{} ({})", name, type );  // "int4 (23)"
```

The function takes the OID by value and returns a view into static storage. It never allocates or contacts the server.
`oid::invalid` and all OIDs outside the mapping return an empty view, including unlisted built-ins and user-defined types.
The lookup cannot tell whether a type exists on the connected server. Use PostgreSQL's `format_type()` for a server-resolved SQL display name.

| Group | Enumerators in `tao::pq::oid` |
|---|---|
| Boolean and numeric | `boolean`, `int2`, `int4`, `int8`, `float4`, `float8`, `numeric`, `money` |
| Strings and binary data | `text`, `bpchar`, `varchar`, `bytea`, `bit`, `varbit` |
| Identifiers | `name`, `oid`, `uuid` |
| Documents and full-text search | `json`, `jsonb`, `xml`, `tsvector`, `tsquery` |
| Network addresses | `inet`, `cidr`, `macaddr`, `macaddr8` |
| Dates and times | `date`, `time`, `timetz`, `timestamp`, `timestamptz`, `interval` |
| Ranges | `int4range`, `int8range`, `numrange`, `daterange`, `tsrange`, `tstzrange` |
| Multiranges | `int4multirange`, `int8multirange`, `nummultirange`, `datemultirange`, `tsmultirange`, `tstzmultirange` |

Each listed type has a corresponding `_array` enumerator.
Type availability depends on the server version. For example, multiranges require PostgreSQL 14 or newer.
The presence of a type constant does not imply a built-in C++ conversion for that type.

The enumeration is open-ended. Other built-in types, extensions and user-defined types can have unnamed OIDs.
Handle these in the `default` branch of a `switch`, and use `std::to_underlying()` to obtain the numeric value.

<a id="built-in-array-and-element-types"></a>

### Array and element OIDs

Use `builtin_array_type()` to find the array OID for an element type and `builtin_element_type()` to go in the opposite direction.
Both functions are available in `<tao/pq/oid.hpp>` and `<tao/pq.hpp>`. They take and return OIDs by value, never allocate and never contact the server.

```c++
[[nodiscard]] constexpr auto tao::pq::builtin_array_type(
   const tao::pq::oid type ) noexcept -> tao::pq::oid;

[[nodiscard]] constexpr auto tao::pq::builtin_element_type(
   const tao::pq::oid type ) noexcept -> tao::pq::oid;
```

```c++
using tao::pq::oid;
static_assert(
   tao::pq::builtin_array_type( oid::int4 )
   == oid::int4_array );
static_assert(
   tao::pq::builtin_element_type( oid::int4_array )
   == oid::int4 );

const std::vector< std::vector< int > > matrix{
   { 1, 2 },
   { 3, 4 }
};
const auto rows = connection->execute(
   "SELECT $1::int[]", matrix );
const auto element =
   tao::pq::builtin_element_type( rows.type( 0 ) );  // int4
```

PostgreSQL uses the same array OID for every dimension. The element of an `integer[][]` value is still `integer`.
Calling `builtin_array_type()` on an array therefore returns `oid::invalid`.
Likewise, `builtin_element_type()` returns `oid::invalid` for any non-array type, including `name`, `bytea`, ranges and multiranges.

Both functions return `oid::invalid` for `oid::invalid` and any OID outside the listed pairs.
For extension or user-defined types, consult [`pg_catalog.pg_type`](https://www.postgresql.org/docs/current/catalog-pg-type.html) on the server.
taoPQ uses `builtin_array_type()` to [type array parameters](Parameter-Type-Conversion.md#array-parameter-types) when the scalar traits supply a known compile-time OID.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
