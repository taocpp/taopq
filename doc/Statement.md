# Statement

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use [positional parameters](#positional-parameters) to pass values separately from the SQL command text.

With an [open connection](Connection.md#creating-a-connection), bind one value for each position in the SQL.
This query returns `42` as an `int`.

```c++
const auto result = connection->execute(
   "SELECT $1::integer + $2", 19, 23 );
const auto sum = result.as< int >();
```

[Execute a statement](#execute) · [Choose an input type](#statement-types) · [Build a parameter list](#dynamic-parameters) · [Reuse a statement](#prepared-statements)

For a variable number of values, [match a list with one array](#matching-a-list-of-values), [build a query with optional filters](#binding-and-generating-placeholders) or [insert several rows](#inserting-several-rows).

## `execute()`

Pass [SQL text](#statement-types) or a [prepared statement identifier](#prepared-statements) followed by zero or more [positional parameters](#positional-parameters).
`execute()` waits for a [`tao::pq::result`](Result.md). In an event loop, [poll a query attempt](Event-Loop.md#running-one-statement) or [send and receive separately](Transaction.md#sending-and-receiving-separately).

<details class="custom-block details">
<summary><code>connection-&gt;execute(statement, args...) → result</code></summary>

```c++
template< statement_type S, typename... As >
   requires internal::statement_parameters< As... >
auto execute( S&& statement, As&&... as ) -> result;
```

</details>

All three receivers share this declaration. Each argument must satisfy [`parameter_type`](Parameter-Type-Conversion.md#checking-parameter-support). The [parameter limit](#parameter-limits) applies to the whole statement.

| Call | Session and transaction |
|---|---|
| [`connection->execute(statement, args...)`](Connection.md#executing-statements) | Uses a temporary direct transaction on this session. |
| [`tr->execute(statement, args...)`](Transaction.md#statement-execution) | Runs in the current transaction or savepoint. |
| [`pool->execute(statement, args...)`](Connection-Pool.md#executing-statements) | Checks out a session for this call. |

[Recovery](Error-Handling.md#recovery) depends on whether [checkout](Connection-Pool.md#borrowing-connections), [submission](Transaction.md#statement-submission), [execution](Transaction.md#statement-outcomes) or result conversion failed.

### Statement types

<details class="custom-block details">
<summary>Definition of <code>statement_type</code></summary>

```c++
template< typename T >
concept statement_type
   = text_type< T >
     || std::same_as< std::remove_reference_t< T >, prepared >
     || std::same_as< std::remove_reference_t< T >,
                      const prepared >
     || std::same_as< std::remove_reference_t< T >,
                      prepared_literal >
     || std::same_as< std::remove_reference_t< T >,
                      const prepared_literal >;
```

</details>

The `tao::pq::statement_type` concept is available from `<tao/pq/statement_type.hpp>` and `<tao/pq.hpp>`.
It constrains the statement argument of `execute()`, `execute_start()`, `stream_start()`, transaction and pipeline `send()`, and the constructors and `start()` functions of `table_reader` and `table_writer`.

* Ordinary SQL accepts `std::string`, `std::string_view`, `char*`, `const char*` and fixed-size character arrays, including string literals.
* [Prepared execution](#prepared-statements) accepts `tao::pq::prepared` and `tao::pq::prepared_literal`.

[`describe()`, `deallocate()` and their nonblocking start methods](Prepared-Statements.md#operations) accept the same argument types. These methods interpret text as a prepared statement name and copy it for the call.

For execution, passing `id.name()` or a view of that name sends the text as ordinary SQL, even when a prepared statement with that name exists.
For a single lookup, pass the SQL directly. If session setup already prepared the same query as `find_user`, use the `_prepared` literal instead.

```c++
using namespace tao::pq::literals;

conn->execute( "SELECT name FROM users WHERE id = $1", 42 );

// Alternatively, after session setup
conn->execute( "find_user"_prepared, 42 );
```

taoPQ copies SQL supplied as a [string view](#string-views). It borrows other SQL text and prepared names for the duration of the call.
Keep borrowed storage alive and its contents unchanged until the call returns.
This also applies to code that runs during the call, including pool checkout callbacks, parameter conversions and logging callbacks.
For example, a callback that captures a borrowed SQL string by reference must leave it untouched.
A custom parameter conversion must leave storage borrowed by other arguments intact.
For example, moving from a string that also supplies the SQL can invalidate the statement before submission.

taoPQ checks the current transaction before converting parameters for submission.
During conversion, including `to_taopq()`, [protocol operations on the same connection](Callbacks.md#callback-reentrancy) throw `std::logic_error`.
If conversion throws, taoPQ propagates the exception without sending the statement. Building a standalone parameter list and converting a completed result do not establish this guard.
Custom parameters must satisfy the [nonthrowing cleanup precondition](Parameter-Type-Conversion.md#parameter-cleanup).

Temporary statements are safe. You can reuse a buffer as soon as `execute_start()`, `stream_start()` or `send()` returns, even before pipeline synchronization or result retrieval.
For COPY, the statement is needed only until the reader or writer constructor or [nonblocking `start()`](Nonblocking-COPY.md#nonblocking-copy) returns.

For reuse, keep the SQL string or prepared identifier. Convert other string-like types explicitly. Let the compiler deduce the statement type and parameter types.

### Text arguments

<details class="custom-block details">
<summary>Definition of <code>text_type</code></summary>

```c++
template< typename T >
concept text_type
   = !std::is_volatile_v< std::remove_reference_t< T > >
     && !std::is_unbounded_array_v< std::remove_reference_t< T > >
     && ( std::same_as< std::decay_t< T >, std::string >
          || std::same_as< std::decay_t< T >, std::string_view >
          || std::same_as< std::decay_t< T >, const char* >
          || std::same_as< std::decay_t< T >, char* > );
```

</details>

The `tao::pq::text_type` concept is available from `<tao/pq/text_type.hpp>` and `<tao/pq.hpp>`.
It constrains [connection strings](Connection.md#creating-a-connection), [pool connection strings](Connection-Pool.md#creating-connection-pools), [large object filenames](Large-Object.md#importing-a-large-object), the name and SQL arguments of `prepare()` and `prepare_start()`, column names, [notification channel names and payloads](Notifications.md#channel-names) and each argument of `connection::password()`.
Each text argument in these calls is a forwarding reference (`T&&`). The compiler deduces each type independently, preserving array bounds and element constness.
Pass the original string, view, pointer or array directly. For types that only convert implicitly to text, supply an explicit `std::string` or `std::string_view`.
Both prepared identifier types satisfy `statement_type`. Neither satisfies `text_type`.
Bound [character array parameters](Parameter-Type-Conversion.md#zero-bytes-in-text) use the same array checks. A null character pointer used as a parameter binds SQL NULL.

Unless documented otherwise, taoPQ borrows text for the call. Keep borrowed storage alive and unchanged through the call, including during callbacks.
When libpq needs a terminating NUL, taoPQ copies a [string view](#string-views) into a temporary string.
Temporary strings are safe. Passing an rvalue does not transfer ownership unless the operation explicitly says so.
For nonblocking operations you can reuse borrowed text as soon as the start method returns, before polling.

The same validation applies to ordinary SQL sent through `execute()`, `execute_start()`, `stream_start()`, `send()` and COPY.
Invalid input throws `std::invalid_argument` before the operation starts, except that notification handler lookup and reset treat invalid channel names as absent. In particular, `connection_pool::execute()` checks SQL before borrowing a connection.

| Argument | Interpretation |
|---|---|
| `std::string` | The entire string is text. Any NUL within its size is invalid. |
| `std::string_view` | Exactly the specified range is text. It needs no terminator. Any NUL within the range is invalid. |
| String literal or `const char[N]` | The only NUL must be the final element. This also rejects zero-padded constant arrays. |
| Mutable `char[N]` buffer | The first NUL ends the text. Unused capacity is ignored. A terminator must occur within the array. |
| `const char*` or `char*` | The pointer must be non-null and point to a valid NUL-terminated string. Only the caller knows the buffer size. |

A literal `nullptr` is rejected at compile time. A null value in a pointer variable is invalid text.
An array passed through a pointer loses its bound. For example, `conn->execute( "SELECT 1\0ignored" )` throws,
while passing a pointer to the same literal sends only `SELECT 1`.
For a padded constant buffer, pass a `std::string_view` with the actual text length.

In a generic wrapper, use a forwarding reference to preserve both the array bound and the element type.
Taking the argument by value converts arrays to pointers. Taking it by `const T&` makes a mutable buffer appear constant,
so any unused space after the terminator causes validation to fail.

```c++
template< tao::pq::statement_type S >
auto query( tao::pq::connection& conn, S&& sql )
{
   return conn.execute( std::forward< S >( sql ) );
}
```

```c++
char buffer[ 32 ] = "SELECT 1";
query( *conn, buffer );  // Uses the first NUL.
query( *conn,
       std::string_view( buffer, sizeof( "SELECT 1" ) - 1 ) );

// Throws std::invalid_argument.
query( *conn, std::as_const( buffer ) );
```

### String views

Pass a `std::string_view` directly when the text occupies part of a larger buffer.
For SQL, taoPQ validates and copies exactly the supplied range into NUL-terminated storage for libpq.
For parameter values, taoPQ also copies the range by default. With [explicit text lengths](Parameter-Type-Conversion.md#explicit-text-lengths) enabled, it borrows a top-level view through the call unless you also pass a dynamic parameter list.
Passing `view.data()` loses the length and requires a valid NUL-terminated string.

```c++
using namespace std::string_view_literals;

const auto sql = "SELECT $1; SELECT 0"sv;
conn->execute( sql.substr( 0, 9 ), 42 );  // SELECT $1
```

The view must refer to valid storage when passed to taoPQ. For SQL, the copy happens before pool checkout,
parameter conversion and logging. A [`tao::pq::prepared`](#prepared-statements) constructed from a view owns a copy of the name.
Copying can allocate and allocation failures propagate to the caller. For repeated execution, keep a `std::string` to avoid copying SQL on each call.

An empty or default-constructed view supplies empty text. It never represents SQL `NULL`.
An empty prepared name throws `std::invalid_argument`. Executing an empty query throws `tao::pq::error`, just like `execute( "" )`.
For types that only convert implicitly to a view, construct the view explicitly.

## Positional Parameters

To prevent SQL injection, never concatenate or format application values into SQL.
Write unquoted [positional parameters➚](https://www.postgresql.org/docs/current/sql-expressions.html#SQL-EXPRESSIONS-PARAMETERS) starting at `$1`.
Pass the original values in order, without SQL escaping.

```c++
tr->execute(
   "INSERT INTO users (name, age) VALUES ($1, $2)",
   "Morgan", 42 );
```

PostgreSQL treats bound values as data even when they contain quotes or other SQL syntax.
You can bind values directly with `execute()`, `execute_start()`, `stream_start()` or `send()` without calling `prepare()`.

```c++
auto find_user( tao::pq::connection& connection,
                const std::string& name )
{
   return connection.execute(
      "SELECT name, age FROM users WHERE name = $1", name );
}
```

Use placeholders for values in commands that accept parameters. For dynamic table or column names, use [`connection::quote_identifier()`](Connection.md#quoting-identifiers).
For SQL keywords such as `ASC` and `DESC`, select from fixed SQL fragments.
Some commands need a different approach. See [COPY](Bulk-Transfer.md#copy-and-query-parameters) and [runtime timeout settings](Timeouts.md#combining-server-and-client-timeouts).

### Parameter types

PostgreSQL infers the type of [string parameters](Parameter-Type-Conversion.md#string-parameters) and ordinary integers from the SQL.
In `WHERE name = $1`, the column provides type information. In `SELECT $1`, PostgreSQL [defaults an unspecified output type to `text`➚](https://www.postgresql.org/docs/17/typeconv-select.html) since version 10.
For example, `conn->execute( "SELECT $1", 42 ).as< int >()` converts the returned text to a C++ integer.
If PostgreSQL cannot infer a type (`indeterminate_datatype`, SQLSTATE `42P18`), cast the placeholder in SQL.
For example, `SELECT $1::text IS NULL` supplies the type that `IS NULL` alone cannot determine. The C++ result type in `as<bool>()` only affects conversion after execution.

### Matching a list of values

Use `= ANY($1)` to compare a column with the elements of one [array parameter](Parameter-Type-Conversion.md#array-parameter-types).
The SQL stays the same for any list length, so you can [prepare it once](#prepared-statements).
This example uses the [tutorial's readers](Getting-Started.md#read-the-rows) on the same connection.

```c++
const std::vector< std::string > names{
   "Grace", "Ada", "Ada"
};

const auto matches = connection->execute(
   "SELECT name FROM readers "
   "WHERE name = ANY($1) ORDER BY name",
   names )
   .as_container< std::vector< std::string > >();  // "Ada", "Grace"
```

An empty vector matches no rows. Repeating a name does not duplicate a matching row. The `ORDER BY` clause determines the output order.
For a filtered view, pass [`tao::pq::as_array(view)`](Parameter-Type-Conversion.md#explicit-array-conversion).

`IN ($1)` compares against one value. PostgreSQL does not expand the parameter into a list.
If your SQL needs a separate position for each element, use [`bind_range()`](#binding-a-range) and [`params.placeholders()`](#binding-and-generating-placeholders). Handle an empty range before generating SQL because `IN ()` is invalid.

### Parameter limits

PostgreSQL accepts up to [65,535 parameters per statement](https://www.postgresql.org/docs/17/limits.html).
The limit counts SQL parameter positions after expanding multi-column values such as pairs and tuples.
taoPQ checks the limit in `execute()`, `execute_start()`, `stream_start()` and `send()` for both ordinary SQL and prepared identifiers.

If the fixed arguments alone exceed the limit, the call is rejected during overload resolution.
Generic code can test this with a dependent `requires` expression.
For example, a pair of scalars fits alongside 65,533 fixed positions. Adding one more scalar exceeds the limit.

Dynamic lists contribute their actual bound positions at runtime. Empty lists contribute no positions.
If the combined count exceeds the limit, taoPQ throws `std::length_error` before sending the statement.

Compiler and standard library limits also apply to the number of C++ arguments and the columns they expand to.
For a large range of values, [`parameter::bind_range()`](#binding-a-range) lets you pass one C++ argument. Each bound position still counts toward the SQL limit.

### Generating placeholders

Use `<tao/pq/placeholder.hpp>` or `<tao/pq.hpp>` to generate SQL positions independently of the values.
Use `placeholders(count)` to start at `$1`. For another starting position, pass a `placeholder_range` with `first` and `count`.
For dynamic queries, you can also [generate placeholders while binding](#binding-and-generating-placeholders).

```c++
namespace tao::pq
{
   struct placeholder_range
   {
      std::size_t first = 1;
      std::size_t count = 0;
   };

   [[nodiscard]] auto placeholder( std::size_t position )
      -> std::string;

   [[nodiscard]] auto placeholders( std::size_t count )
      -> std::string;
   [[nodiscard]] auto placeholders( placeholder_range range )
      -> std::string;
}
```

| Call | Returned SQL |
|---|---|
| `tao::pq::placeholder( 3 )` | `$3` |
| `tao::pq::placeholders( 3 )` | `$1, $2, $3` |
| `tao::pq::placeholders( { .first = 4, .count = 2 } )` | `$4, $5` |
| `tao::pq::placeholders( 0 )` | Empty string |

Positions are one-based. Passing zero for `position` or `first` throws `std::invalid_argument`.
A position or range beyond `PQ_QUERY_PARAM_MAX_LIMIT` (65,535) throws `std::length_error`. The starting position must be valid even for a count of zero.
The functions return owning strings and have no connection or binding state. Supply any parentheses or casts in the surrounding SQL.

```c++
const auto sql = "INSERT INTO users (name, age) VALUES ("
   + tao::pq::placeholders( 2 ) + ")";
connection->execute( sql, "Morgan", 42 );
```

## Dynamic parameters

Use `tao::pq::parameter` to build a parameter list before calling `execute()`, `execute_start()`, `stream_start()` or `send()`.
The list grows as you bind values, up to the [per-statement limit](#parameter-limits).

| Task | Methods | Important notes |
|---|---|---|
| Create or copy a list | [Constructors](#constructing-a-list) · [Copy and move](#copying-and-combining-lists) | Copies share captured values |
| Inspect a list | [`max_size()`, `size()`, `empty()`](#inspecting-a-parameter-list) | Count SQL positions |
| Add or replace values | [`bind()`, `reset()`](#appending-and-replacing-values) | `reset()` clears the list |
| Expand a range | [`bind_range()`](#binding-a-range) | One element at a time |
| Generate a `VALUES` list | [`bind_rows()`](#inserting-several-rows) | One placeholder group per element |
| Build SQL as you bind | [`bind_placeholder()`, `bind_placeholders()`](#binding-and-generating-placeholders) | Return placeholder text |

### Constructing a list

`parameter params;` starts empty. Pass one or more bindable values to populate it using the [binding rules](#appending-and-replacing-values).
A single parameter list selects a [copy or move constructor](#copying-and-combining-lists).
With two or more arguments, the constructor [combines the bindings](#combining-input-lists) and leaves all input lists unchanged, even if passed with `std::move`.
If construction fails, no list is returned. Conversions may already have consumed ordinary arguments.

<details class="custom-block details">
<summary><code>parameter(args...) → parameter</code></summary>

```c++
explicit parameter() noexcept = default;
template< parameter_type A, parameter_type... As >
   requires( ( sizeof...( As ) != 0 )
             || !parameter_type_dynamic< A > )
explicit parameter( A&& a, As&&... as );
```

</details>

### Inspecting a parameter list

```c++
[[nodiscard]] auto size() const noexcept -> std::size_t;
[[nodiscard]] static constexpr auto max_size() noexcept
   -> std::size_t;
[[nodiscard]] auto empty() const noexcept -> bool;
```

`parameter::max_size()` returns the PostgreSQL limit of 65,535 SQL positions (`PQ_QUERY_PARAM_MAX_LIMIT`).
`size()` counts the SQL parameter positions currently bound, including NULLs. A pair of scalar values takes two positions.
`empty()` returns `true` when no positions are bound. All three methods are `noexcept`.

### Appending and replacing values

<details class="custom-block details">
<summary><code>params.bind(args...), params.reset(args...) → void</code></summary>

```c++
template< parameter_type... As >
void bind( As&&... as ) noexcept( sizeof...( As ) == 0 );
template< parameter_type... As >
void reset( As&&... as ) noexcept( sizeof...( As ) == 0 );
```

</details>

Both calls are `noexcept` with no arguments. With arguments, size checks or conversions can throw.

`bind(args...)` appends values in order. Both `bind()` and `reset()` return `void`. Appending only empty lists leaves the bindings unchanged, even at the limit.
Use [`bind_range()`](#binding-a-range) to append each element of a range in one operation.
`reset(args...)` replaces the current bindings. It clears the destination when called without arguments or with only empty lists.
The [argument access rules](Parameter-Type-Conversion.md#argument-access-during-dynamic-binding) explain which traits constructor taoPQ selects for values and references.

```c++
tao::pq::parameter params;
params.bind( std::pair( 1, 2 ) );  // size() == 2
params.bind( params );            // 1, 2, 1, 2
params.reset( 42 );               // size() == 1
params.reset();                   // empty() == true
```

### Combining input lists

You can pass several lists and ordinary arguments to `execute()`, `execute_start()`, `stream_start()` or `send()`. Each list contributes its bound positions in order.

```c++
const tao::pq::parameter ages( 18, 30 );
const tao::pq::parameter page( 10, 0 );

const auto rows = connection->execute(
   "SELECT name FROM users WHERE age BETWEEN $1 AND $2 "
   "AND name LIKE $3 ORDER BY name LIMIT $4 OFFSET $5",
   ages, "M%", page );
```

Submission borrows the lists’ captured values and [combines their parameter arrays](Performance.md#building-dynamic-parameter-lists).
taoPQ forwards ordinary arguments such as `"M%"` above to their [parameter traits](Parameter-Type-Conversion.md#argument-access-during-dynamic-binding).
The traits can borrow data through submission with or without a list.
Keep borrowed data and input lists alive and unchanged until the call returns, including during [pool checkout](Connection-Pool.md#executing-statements), conversion and logging callbacks.
After `send()` returns, you can reuse or destroy both the lists and the argument buffers before reading the result.

When binding one list into another, keep each input list alive and unchanged through the binding call.
Binding or submitting a list leaves its bindings available even if you pass it with `std::move`. [Move construction and move assignment](#copying-and-combining-lists) transfer the bindings.

**Self-binding.** You can pass the destination itself to `bind()`, `bind_placeholders()` or `reset()`.
Each occurrence supplies the bindings from the start of the call. For example, `params.reset( params )` preserves the bindings.

> [!WARNING]
> While an operation modifies a list, you must keep the destination alive. Your code must not access it, even to inspect or copy it.
> This applies during conversion, range traversal and cleanup, including destruction of old bindings.
> You may still pass the destination itself as an explicit binding argument as described above.

**Exception safety.** If the resulting list would exceed `max_size()`, taoPQ throws `std::length_error`.
Except for [unsized ranges](#binding-a-range), taoPQ checks the total before converting any argument.
If allocation, conversion or validation fails, `bind()`, `bind_range()`, `bind_rows()` and `reset()` leave the destination unchanged and immediately reusable.
A conversion may already have modified a mutable argument or moved from an rvalue. These effects persist.

Default construction, move construction and move assignment, and calls to `bind()`, `bind_placeholders()` and `reset()` without arguments are `noexcept`.
Self-assignment and zero-argument `bind()` and `bind_placeholders()` do nothing.

### Binding a range

<details class="custom-block details">
<summary><code>params.bind_range(range) → void</code></summary>

```c++
template< internal::bindable_range R >
void bind_range( R&& range );
```

</details>

Use `params.bind_range(range)` to bind each element of an input range separately. It takes the range by forwarding reference (`R&&`) and returns `void`.
Each element needs a [direct binding](Parameter-Type-Conversion.md#checking-parameter-support). Proxy elements can also convert to a bindable value type as described below.
For grouped placeholders, use [`bind_rows()`](#inserting-several-rows).

`bind_range()` appends the elements in iteration order. Each element expands exactly as a separate argument to `bind()`, with the same [argument access rules](Parameter-Type-Conversion.md#argument-access-during-dynamic-binding).
For example, a pair of integers contributes two positions. A SQL NULL occupies a position. An empty range leaves the list unchanged even at the limit.

```c++
const std::array ids{ 10, 20 };
tao::pq::parameter params;
params.bind( ids );        // $1 is one PostgreSQL array.
params.bind_range( ids );  // $2 is 10 and $3 is 20.

const bool same = connection->execute(
   "SELECT $1 = ARRAY[$2::int, $3]", params ).as< bool >();
```

The cast on `$2` makes PostgreSQL compare integer arrays. Without it, PostgreSQL infers `text[]` for the array constructor.

Pass an input range such as a vector, span, filtered view or [typed result view](Result.md#typed-iteration).
Elements must support direct binding with a fixed number of columns. Use `bind()` to combine dynamic parameter lists.
taoPQ uses the dereferenced element directly when possible, preserving the bounds of character buffers.
For a proxy value without a direct binding, such as `std::vector<bool>::reference`, taoPQ accepts an implicit conversion to the range's bindable value type.
To bind a string as one text value, use `bind(text)`. `bind_range(text)` processes individual characters, including the terminator of a built-in array.

The call traverses the range once and captures each element before advancing. Temporary ranges are safe.
Each element is forwarded as yielded by the iterator. For example, `bind_range( std::move(vec) )` still passes ordinary `std::vector<T>` elements as lvalues. An iterator that yields rvalues can transfer ownership, for example of a `std::string`.
Keep the range valid throughout traversal and any borrowed element data valid until capture finishes.

With [typed COPY iteration](Bulk-Transfer.md#typed-copy-iteration), `bind_range()` can block while reading rows.
It captures each name before the next read invalidates the string view. If binding fails partway through COPY, [finish the transfer](Bulk-Transfer.md#finishing-a-transfer) before reusing the connection.
This example uses the [two-row temporary table](Bulk-Transfer.md#typed-copy-iteration) on the same connection.

```c++
tao::pq::table_reader reader(
   connection->direct(),
   "COPY (SELECT id, name FROM people ORDER BY id) "
   "TO STDOUT" );

tao::pq::parameter params;
params.bind_range(
   reader.iter< std::tuple< int, std::string_view > >() );

const auto rows = connection->execute(
   "VALUES ($1, $2), ($3, $4)", params );
```

**Size limit and failure.** Previous bindings count toward `max_size()`.

* For a sized range, taoPQ checks the whole batch before converting any element.
* For an unsized range, taoPQ checks that the next element fits before dereferencing the iterator. Finding or advancing to the first excess element can already consume input or run a predicate.

Exceeding the limit throws `std::length_error`. Exceptions from iteration and conversion propagate.
On failure the destination retains its previous bindings. Input consumption, moves and other side effects are not undone.

**Binding one array.** To bind a view as one array, use [`tao::pq::as_array()`](Parameter-Type-Conversion.md#explicit-array-conversion).
Even an empty view supplies one position. Conversion traverses the view before `bind()` starts.

```c++
tao::pq::parameter params;
params.bind(
   tao::pq::as_array( std::views::iota( 10, 13 ) ) );

const auto rows = connection->execute(
   "SELECT $1::int[]", params );  // 10, 11, 12
```

### Binding and generating placeholders

<details class="custom-block details">
<summary><code>params.bind_placeholder(value), params.bind_placeholders(args...) → std::string</code></summary>

```c++
template< parameter_type_direct A >
   requires( parameter_traits< std::decay_t< A > >::columns == 1 )
[[nodiscard]] auto bind_placeholder( A&& a ) -> std::string;
template< parameter_type... As >
[[nodiscard]] auto bind_placeholders( As&&... as ) noexcept(
   sizeof...( As ) == 0 ) -> std::string;
```

</details>

`bind_placeholders()` with no arguments is `noexcept` and returns an empty string.

Use `bind_placeholder(value)` to append a single value and get its position in one call.
This method accepts only direct parameter types that supply exactly one SQL position. The constraint is checked at compile time.

Here `pattern` has type `std::optional<std::string>` and `min_age` has type `std::optional<int>`. An empty optional omits that filter.
The pattern uses PostgreSQL's `ILIKE` syntax. For example, `"Ad%"` matches names or email addresses starting with `Ad`, ignoring case.

```c++
tao::pq::parameter params;
std::string sql = "SELECT name FROM users WHERE TRUE";

if( pattern ) {
   const auto search = params.bind_placeholder( *pattern );
   sql += " AND (name ILIKE " + search
      + " OR email ILIKE " + search + ")";
}
if( min_age ) {
   sql += " AND age >= "
      + params.bind_placeholder( *min_age );
}

const auto users = connection->execute( sql, params );
```

Reusing `search` binds the pattern just once. The age gets `$2` when a pattern is present and `$1` otherwise.
Only placeholder text goes into the SQL. Pass values separately, including strings containing quotes.
Binding preserves the wildcard meaning of `%` and `_`. For an exact match, use `=`.

```c++
[[nodiscard]] auto placeholders() const -> std::string;
```

Use `bind_placeholders(args...)` for a group of arguments, multi-column values or other dynamic lists.
It returns only the newly appended positions, separated by a comma and space. Calling `placeholders()` on the list returns all its positions without changing it.

```c++
tao::pq::parameter params( 7 );
const auto row = params.bind_placeholders(
   std::pair( "Alice", 21 ) );  // "$2, $3"
const auto all = params.placeholders();  // "$1, $2, $3"
```

Each SQL position counts, including every NULL. With no arguments or only empty lists, `bind_placeholders()` returns an empty string and leaves the bindings unchanged.
The methods number from the beginning of the list. Include any preceding fixed values in that same list, as in the example above.
Sequence separate binding calls in separate statements when order matters. C++ can evaluate operands of a concatenation in either order.

`bind_placeholder()` and `bind_placeholders()` capture values like `bind()`, with the same [ownership and reentrancy rules](#dynamic-parameters).
Size, conversion, validation or formatting failures leave the destination unchanged. Ordinary arguments passed with `std::move` might already have been consumed.
Once the method returns, the binding is complete. A subsequent failure while appending SQL to your own string cannot undo it.
All three methods return owning `std::string` values. They survive changes to the list and its destruction. If you replace or reorder the bindings, check that the SQL still refers to the intended values.

### Inserting several rows

Use `params.bind_rows(range)` to bind a range and generate the parenthesized placeholder groups for a `VALUES` clause.
For example, if each user supplies a name and age, two users give `($1, $2), ($3, $4)`.

```c++
tao::pq::parameter params;
const auto rows = params.bind_rows( users );
if( !rows.empty() ) {
   connection->execute(
      "INSERT INTO users (name, age) VALUES " + rows, params );
}
```

The [runnable example](../example/aggregate_readers/main.cpp) binds a range of aggregates and reads the inserted rows with `RETURNING`.

<details class="custom-block details">
<summary><code>params.bind_rows(range) → std::string</code></summary>

```c++
template< internal::bindable_range R >
[[nodiscard]] auto bind_rows( R&& range ) -> std::string;
```

</details>

`bind_rows()` accepts and captures the same inputs as [`bind_range()`](#binding-a-range), including single-pass ranges.
It returns an owning string for the newly appended positions, starting after any earlier bindings.
Each element contributes one group with a placeholder per column, including NULLs. A scalar contributes a group such as `($1)`.
An empty range leaves the list unchanged and returns an empty string. Skip the statement in that case.

The same [size limits and failure guarantees](#binding-a-range) apply. A formatting failure also leaves the list unchanged, even if the operation consumed the input.

With two positions per row and no other parameters, one statement can insert up to `tao::pq::parameter::max_size() / 2` rows (32,767). For larger transfers, [compare multi-row inserts with COPY](Bulk-Transfer.md#writing-data).
If you need separate statements, [pipeline mode](Pipeline.md#choosing-pipeline-mode) can reduce waits between submissions.

### Copying and combining lists

<details class="custom-block details">
<summary>Copy, move and destruction of parameter</summary>

```c++
parameter( const parameter& p );
parameter( parameter&& ) noexcept = default;
~parameter() = default;
auto operator=( const parameter& p ) -> parameter&;
auto operator=( parameter&& ) noexcept -> parameter& = default;
```

</details>

```c++
tao::pq::parameter user( std::string( "Morgan" ), 42 );
auto copy = user;
user.reset();

tao::pq::parameter combined( copy, true );
copy.reset();
connection->execute(
   "INSERT INTO users (name, age, active) "
   "VALUES ($1, $2, $3)",
   combined );
```

Copying a list or binding it into another list shares ownership of the captured values without converting them again.
Each list owns its [parameter arrays](Performance.md#building-dynamic-parameter-lists).
Copy construction, copy assignment and `reset(other)` can allocate and throw. If copying fails, the source and any existing destination remain unchanged.
You can append to, reset or destroy the original list without invalidating the other lists.
Move construction and move assignment transfer the list and leave the source empty and reusable.

**Binding lifetime.** Construction, `bind()`, `bind_range()`, `bind_rows()` and `reset()` capture each value at binding time.
You can change or destroy the original data after binding, even when you pass a string view, a C string or a binary view.
For example, you can reuse one buffer in a loop. Each `bind()` saves the current value. Passing the buffer separately to `execute()` sends its latest contents too.

```c++
tao::pq::parameter rows;
char buffer[] = "row-0";
for( const char digit : { '1', '2', '3' } ) {
   buffer[ 4 ] = digit;
   rows.bind( buffer );
}

buffer[ 4 ] = 'x';
// Sends row-1, row-2, row-3 and row-x, in that order.
connection->execute( "SELECT ARRAY[$1, $2, $3, $4]::text[]", rows, buffer );
```

Capturing a view copies its data. You can transfer ownership of a large `std::string` by moving it into the list.
Binding [byte arrays, vectors and spans](Binary-Data.md#binary-parameters) stores an owned hexadecimal encoding, even when passed an rvalue byte vector.
Binding a [`binary_parameter`](Binary-Data.md#binary-wire-format) copies the raw bytes.
Dynamic parameters preserve the [SQL type and NULL behavior](Parameter-Type-Conversion.md#null) of the original conversion.
For custom traits that borrow an implicit conversion temporary, see the [lifetime rules for direct and nested parameters](Parameter-Type-Conversion.md#taopqparameter_traits-t-).

## Multi-Query Commands

Each call to `execute()` accepts a single SQL command, including when you pass zero parameters. To run several commands atomically, call `execute()` separately for each command on the same [transaction](Transaction.md), then commit.

## Prepared Statements

<details class="custom-block details">
<summary><code>prepared(name) → prepared</code></summary>

```c++
explicit prepared( const prepared_literal literal );
template< text_type T >
explicit prepared( T&& name );
```

</details>

```c++
namespace literals
{
   [[nodiscard]] consteval auto operator""_prepared(
      const char* name,
      std::size_t size ) -> prepared_literal;
}

// prepared_literal
[[nodiscard]] constexpr auto name() const noexcept
   -> std::string_view;
```

**Plain strings passed to `execute()`, `execute_start()`, `stream_start()` or `send()` always mean SQL.** Pass a prepared identifier to have PostgreSQL look up the case-sensitive name on the session executing the command.

When a [pool initializer](Connection-Pool.md#initializing-new-connections) prepares `find_user` on every session, the calling code only needs the name.

```c++
using namespace tao::pq::literals;

const auto name = pool->execute( "find_user"_prepared, 42 )
   .as< std::string >();
```

The `_prepared` literal produces a `tao::pq::prepared_literal`. The compiler [checks the entire name](Prepared-Statements.md#choosing-a-name) for emptiness and embedded NULs. For example, `"report-v2"_prepared` is valid and `"bad\0name"_prepared` fails to compile.
Its `constexpr` member `name() const noexcept` returns a `std::string_view` into the NUL-terminated literal. The view remains valid for the lifetime of the program.
Passing the literal directly to `execute()`, `execute_start()`, `stream_start()`, `send()` or the [description and deallocation functions](Prepared-Statements.md#prepared-statements) requires no runtime name validation, copying or allocation.

When you prepare and execute together, keep the identifier returned by `prepare()` to avoid repeating the name.
Prepare the statement once per session. To replace it, [deallocate the old statement](Prepared-Statements.md#preparing-and-deallocating) before reusing the name.
Check [statement migration](Migration.md#statement-and-session-changes) when upgrading.

```c++
const auto insert_user = connection->prepare(
   "insert_user",
   "INSERT INTO users (name, age) VALUES ($1, $2)" );

connection->execute( insert_user, "Morgan", 42 );
connection->execute( insert_user, "Tom", 41 );
connection->execute( insert_user, "Jerry", 29 );
```

Both identifier types are copyable and movable. A `tao::pq::prepared` owns its name. To obtain an owning identifier from a `prepared_literal`, construct it explicitly.
This copies the name without repeating validation and may allocate.

```c++
using namespace tao::pq::literals;

const tao::pq::prepared owned( "find_user"_prepared );
```

<details class="custom-block details">
<summary><code>id.name() → const std::string&amp; (lvalue) or std::string (rvalue)</code></summary>

```c++
[[nodiscard]] auto name() const& noexcept -> const std::string&;
[[nodiscard]] auto name() && noexcept -> std::string;
[[nodiscard]] auto name() const&& -> std::string;
```

</details>

For an owning `prepared`, the return type of `name()` depends on how you call it.

| Identifier | Return type | Ownership |
|---|---|---|
| Lvalue, including a const lvalue | `const std::string&` | Borrows the stored name. The accessor is `noexcept`. |
| Non-const rvalue | `std::string` | Moves the name out of the identifier. The accessor is `noexcept`. |
| Const rvalue | `std::string` | Copies the name. Allocation can throw. |

```c++
const auto& borrowed = insert_user.name();
const auto copy = insert_user.name();
const auto name = tao::pq::prepared( "insert_user" ).name();
```

Keep the identifier alive and unchanged while relying on a borrowed name. Calling `std::move(id).name()` consumes the name.
When calling `name()` on a temporary, keep the returned string. Saving only a `std::string_view` or `const char*` into it leaves a dangling view or pointer at the end of the expression.

Execution borrows the validated name directly from the identifier. If a move leaves the name empty, executing that identifier throws `std::invalid_argument` before sending a command.
The identifier holds no connection or SQL text. Destroying it leaves the server-side statement intact.
Execution resolves the name on the current connection, so the same identifier can refer to different statements in different sessions.
After deallocation and preparation under the same name, an existing identifier refers to the new statement.
When using [`binary_parameter`](Binary-Data.md#binary-wire-format), you must ensure that the corresponding parameter has type `bytea` on each session where you execute the statement.

For a name supplied at runtime, construct `tao::pq::prepared` explicitly.

```c++
connection->execute(
   tao::pq::prepared( statement_name ), "Alice", 32 );
```

The `prepared` constructor for text arguments [checks the name](Prepared-Statements.md#choosing-a-name) at runtime and throws `std::invalid_argument` for invalid names without including the supplied text in the diagnostic.
The constructor accepts [text arguments](#text-arguments) and validates the name before copying it or moving it from an rvalue `std::string`.
If validation fails, the original string remains unchanged.
Neither constructing a `prepared` nor using a `_prepared` literal prepares a statement or checks whether it exists on the server.

When executing a missing statement, PostgreSQL reports the error as `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`).
This server error can abort an active database transaction. There is no fallback to SQL. [Deallocating a missing statement](Prepared-Statements.md#prepared-statements) succeeds.
Each pool checkout can use a different session. [Prepare statements on every new connection](Connection-Pool.md#initializing-new-connections) or keep the same borrowed connection for preparation and execution.

## Type Conversion

A tuple can supply several positional parameters. A [registered aggregate](Aggregate-Support.md) can supply one position per member.
See [parameter type conversion](Parameter-Type-Conversion.md) for built-in types and custom encoders.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
