# Result

When [executing statements](Statement.md) you receive a result object.
A result comes in two flavours, depending on what statement was executed.

When executing a [query statement➚](https://www.postgresql.org/docs/current/queries-overview.html), the database returns a result set, i.e. any number of rows containing one or more fields of data.

When executing non-query statements, you can usually only extract the number of affected rows.

Query results can be iterated or conveniently converted into a C++ data structure.
See [ranges and views](#ranges-and-views) for lifetimes and [typed iteration](#typed-iteration) to convert rows on demand without building a container.
Predefined types include most arithmetic C++ data types, STL containers, `std::pair`/`std::tuple`, and `std::optional` for [nullable➚](https://en.wikipedia.org/wiki/Nullable_type) values.
Again custom types can be added with custom conversion functions.

## Expected rows and columns

`result::as<T>()` requires exactly one row. `result::optional<T>()` accepts zero or one row and returns `std::nullopt` for zero rows.
Both require the number of columns expected by `T`, even when `optional<T>()` returns `std::nullopt`. The same column check applies to `row::as<T>()` and `table_row::as<T>()`, including slices.
Container conversions such as `vector()` and `map()` check the column count against the container's `value_type` before constructing the container, even for an empty result.
A count mismatch throws [`tao::pq::result_error`](Error-Handling.md#result-errors).

```c++
const auto rows = connection->execute( "SELECT 1, 2 WHERE FALSE" );
const auto pairs = rows.vector< std::pair< int, int > >();  // Empty vector.
const auto value = rows.optional< int >();                  // Throws result_error.
```

Commands without a result set have zero columns, so `optional<int>()` and `vector<int>()` both throw. Use `rows_affected()` when the command reports an affected row count.

An empty result and a row containing SQL NULL are different. For example, `result::optional<int>()` throws `tao::pq::conversion_error` for one row containing NULL.
Use `result::as<std::optional<int>>()` for exactly one row with a nullable integer.
If the row and its value can both be absent, see [composing optional results](Result-Type-Conversion.md#composing-optional-results).

## Explicit result assertions

Use these checks when processing rows manually or verifying how many rows a statement affected.
They run in all builds, take the expected count by value and return `void`. You can call them on const or temporary results.

| Assertion | Exact count checked |
|---|---|
| `expect_rows(n)` | `size()`, the number of rows in this result |
| `expect_columns(n)` | `columns()`, even for empty results and prepared statement descriptions |
| `expect_rows_affected(n)` | `rows_affected()`, the count reported by PostgreSQL |

An unexpected count throws [`tao::pq::result_error`](Error-Handling.md#result-errors) with the expected and actual counts.
If PostgreSQL supplies no affected row count, as for `CREATE TABLE`, `expect_rows_affected()` throws `std::logic_error` even when you expect zero.
An `UPDATE` that matches no rows reports zero, so `expect_rows_affected( 0 )` succeeds.

```c++
const auto rows = connection->execute( "SELECT id, name FROM users WHERE id = $1", id );
rows.expect_rows( 1 );
rows.expect_columns( 2 );
const auto name = rows[ 0 ].get< std::string >( 1 );
```

An update affecting three rows returns zero rows and zero columns unless it has a `RETURNING` clause.
With `RETURNING id`, the same update returns three rows and one column. Both results satisfy `expect_rows_affected( 3 )`.

The checks inspect only the current result. They perform no database I/O and leave the result, connection and transaction unchanged, even on failure.
During [streaming](Transaction.md#streaming-query-results), `expect_rows()` checks each individual result, including the final empty result.
Only use `expect_rows_affected()` where the [command completion tag](#non-query-results) supplies a count. Continue consuming the stream after a failed check or follow the usual recovery procedure.

**A failed assertion cannot undo an autocommitted statement.** To make the change conditional on the count, check it before committing an explicit transaction.
For example, an optimistic update can require exactly one matching document version.

```c++
const auto tr = connection->transaction();
try {
   tr->execute( "UPDATE documents SET content = $1, version = version + 1 "
                "WHERE id = $2 AND version = $3",
                content, id, version ).expect_rows_affected( 1 );
}
catch( const tao::pq::result_error& ) {
   tr->rollback();
   throw;
}
tr->commit();
```

## Copying, moving and assigning results

A `tao::pq::result` owns a share of one PostgreSQL result.
You can keep the result after the transaction ends and the connection closes.
The pointer returned by `underlying_raw_ptr()` is borrowed. Never call `PQclear()` on it. The last owner releases the native result automatically.

Copying or moving a result shares the same `PGresult` without copying any rows.
The source remains fully usable after either operation, including through previously obtained views.
Construction from another result, assignment and `std::swap` are non-throwing. Assignment requires a non-const lvalue destination.
Use `std::optional< tao::pq::result >` when you have no result yet. A result has no default constructor or equality comparison.

**Assignment invalidates views into the destination.** Swapping two results invalidates views into both. Self-copy and self-move assignment leave the result and its views unchanged.
These rules cover rows, slices, fields, iterators, typed ranges, borrowed values such as `std::string_view` and `const char*`, and pointers returned by `underlying_raw_ptr()`.
Keep the result unchanged throughout iteration and conversion, including inside callbacks and custom traits that can access it through another reference.

To keep using the old data, copy the result **before** borrowing from it and take views from the retained copy.

```c++
auto current = connection->execute( "SELECT 'Ada'" );
const auto previous = current;
const auto name = previous.as< std::string_view >();
current = connection->execute( "SELECT 'Grace'" );
// name still refers to "Ada" through previous.
```

## Temporary results and borrowing

You can use `operator[]` and `at()` on a temporary result to inspect a field or convert it to a [self-contained value](Result-Type-Conversion.md#self-contained-and-borrowed-results).
Finish using borrowed data within the same full expression. In the following declarations the temporary result is destroyed at the semicolon.

```c++
const auto name = connection->execute( "SELECT 'Ada' AS name" ).at( 0 ).at( "name" ).as< std::string >();
const bool matches = connection->execute( "SELECT 'Ada'" )[ 0 ][ 0 ].view() == "Ada";

// These compile, but both would dangle after the semicolon.
// const auto row = connection->execute( "SELECT 'Ada'" )[ 0 ];
// const auto text = connection->execute( "SELECT 'Ada'" )[ 0 ][ 0 ].view();
```

Saving a row, field, slice or view does not extend the result's lifetime. To use one later, give the result a name.

```c++
const auto rows = connection->execute( "VALUES ('Ada'), ('Grace')" );
const auto first = rows.at( 0 ).as< std::string_view >();
const auto names = rows.vector< std::string_view >();
```

The compiler rejects direct conversions such as `connection->execute( sql ).as< std::string_view >()`.
The same restriction covers borrowed elements in optionals, pairs, tuples, aggregates and containers, including map keys and values.
Once you select a row or field, its conversion methods cannot tell whether the result was a temporary.
Calling `get()`, `underlying_raw_ptr()`, `iter<T>()` or any iterator accessor directly on a result requires an lvalue.
The same restrictions apply to `std::move( rows )`.

A range-based loop keeps the result alive through the loop. Copy any data you want to keep afterwards.

```c++
for( const auto row : connection->execute( "VALUES ('Ada'), ('Grace')" ) ) {
   const auto name = row.as< std::string_view >();
   // Use name here.
}
```

Copies of a result share the underlying `PGresult`. Rows, fields and iterators refer to the specific C++ result object that produced them.
Keep that object alive and [unchanged](#copying-moving-and-assigning-results) even if another result shares its storage.
The compiler cannot detect all lifetime errors, such as returning a view into a local result from a function.

## Synopsis

Don't be intimidated by the size of the API, as you can see several methods are just single-line convenience forwarders.

The synopsis omits the deleted overloads that enforce the [restrictions on temporary results](#temporary-results-and-borrowing).

```c++
namespace tao::pq
{
   struct null_t final
   {
      explicit constexpr null_t( int ) {}
   };

   inline constexpr null_t null{ 0 };

   class row;
   class field;

   class result final
   {
   public:
      result( const result& ) noexcept;
      result( result&& ) noexcept;
      auto operator=( const result& ) & noexcept -> result&;
      auto operator=( result&& ) & noexcept -> result&;
      ~result();

      using value_type = row;
      using size_type = std::size_t;
      using difference_type = std::ptrdiff_t;

      using reference = value_type;
      using const_reference = value_type;

      using const_iterator = internal::view_iterator< result, value_type, const result* >;
      using iterator = const_iterator;
      using const_reverse_iterator = internal::reverse_view_iterator< result, value_type, const result* >;
      using reverse_iterator = const_reverse_iterator;

      // command information
      auto status() const noexcept -> result_status;
      auto command_tag() const -> std::string;
      bool has_rows_affected() const noexcept;
      auto rows_affected() const -> std::size_t;

      // explicit result assertions
      void expect_rows( std::size_t expected ) const;
      void expect_columns( std::size_t expected ) const;
      void expect_rows_affected( std::size_t expected ) const;

      // prepared statement parameters
      auto parameters() const noexcept -> std::size_t;
      auto parameter_type( std::size_t parameter ) const -> oid;

      // information about the returned fields
      auto columns() const noexcept -> std::size_t;

      auto name( const std::size_t column ) const -> std::string;
      auto type( const std::size_t column ) const -> oid;
      auto type_modifier( const std::size_t column ) const -> int;
      auto table( const std::size_t column ) const -> oid;
      auto table_column( const std::size_t column ) const -> int;
      template< text_type T >
      auto index( T&& in_name ) const -> std::size_t;

      // size of the result set
      bool empty() const noexcept;
      auto size() const noexcept -> std::size_t;

      // iteration
      template< result_type T >
      [[nodiscard]] auto iter() const&;

      template< internal::result_element T, internal::result_element U, internal::result_element... Ts >
         requires result_type< std::tuple< T, U, Ts... > >
      [[nodiscard]] auto iter() const&;

      auto begin() const& noexcept -> const_iterator;
      auto end() const& noexcept -> const_iterator;

      auto cbegin() const& noexcept -> const_iterator;
      auto cend() const& noexcept -> const_iterator;

      auto rbegin() const& noexcept -> const_reverse_iterator;
      auto rend() const& noexcept -> const_reverse_iterator;

      auto crbegin() const& noexcept -> const_reverse_iterator;
      auto crend() const& noexcept -> const_reverse_iterator;

      // get basic information about a field
      bool is_null( const std::size_t row, const std::size_t column ) const;
      auto get( const std::size_t row, const std::size_t column ) const& -> const char*;

      // access rows
      auto operator[]( const std::size_t row ) const& noexcept -> pq::row;
      auto at( const std::size_t row ) const& -> pq::row;

      // convenience conversions for whole result sets

      // expects size()==1, converts the only row to T
      template< typename T >
      auto as() const& -> T;

      template< internal::optional_result T >
      auto optional() const& -> std::optional< T >;

      // convenience conversions to pair/tuple
      template< internal::result_element T, internal::result_element U >
         requires result_type< std::pair< T, U > >
      [[nodiscard]] auto pair() const&
      {
         return as< std::pair< T, U > >();
      }

      template< internal::result_element... Ts >
         requires result_type< std::tuple< Ts... > >
      [[nodiscard]] auto tuple() const&
      {
         return as< std::tuple< Ts... > >();
      }

      // convert each row into T::value_type and add to a container of type T
      template< typename T >
         requires internal::result_container< T, row >
      [[nodiscard]] auto as_container() const& -> T;

      // convenience conversions to standard containers
      template< internal::vector_element T, typename... Ts >
         requires internal::result_container< std::vector< T, Ts... >, row >
      [[nodiscard]] auto vector() const& -> std::vector< T, Ts... >;

      template< internal::container_object K, internal::mapped_element V, typename... Ts >
         requires internal::result_container< std::map< K, V, Ts... >, row >
      [[nodiscard]] auto map() const& -> std::map< K, V, Ts... >;

      // access underlying result pointer from libpq
      auto underlying_raw_ptr() & noexcept -> PGresult*;
      auto underlying_raw_ptr() const& noexcept -> const PGresult*;
   };

   class row final
   {
   public:
      using value_type = field;
      using size_type = std::size_t;
      using difference_type = std::ptrdiff_t;

      using reference = value_type;
      using const_reference = value_type;

      using const_iterator = internal::view_iterator< row, value_type >;
      using iterator = const_iterator;
      using const_reverse_iterator = internal::reverse_view_iterator< row, value_type >;
      using reverse_iterator = const_reverse_iterator;

      auto slice( const std::size_t offset, const std::size_t in_columns ) const -> row;

      auto columns() const noexcept -> std::size_t;

      auto name( const std::size_t column ) const -> std::string;
      auto type( const std::size_t column ) const -> oid;
      auto type_modifier( const std::size_t column ) const -> int;
      auto table( const std::size_t column ) const -> oid;
      auto table_column( const std::size_t column ) const -> int;
      template< text_type T >
      auto index( T&& in_name ) const -> std::size_t;

      // iteration
      auto begin() const -> const_iterator;
      auto end() const -> const_iterator;

      auto cbegin() const -> const_iterator;
      auto cend() const -> const_iterator;

      auto rbegin() const noexcept -> const_reverse_iterator;
      auto rend() const noexcept -> const_reverse_iterator;

      auto crbegin() const noexcept -> const_reverse_iterator;
      auto crend() const noexcept -> const_reverse_iterator;

      bool is_null( const std::size_t column ) const;
      auto get( const std::size_t column ) const -> const char*;

      template< typename T >
      auto get( const std::size_t column ) const -> T;

      template< internal::optional_result_for< row > T >
      auto optional( const std::size_t column ) const
      {
         return get< std::optional< T > >( column );
      }

      template< typename T >
      auto as() const -> T;

      template< internal::optional_result_for< row > T >
      auto optional() const
      {
         return as< std::optional< T > >();
      }

      template< internal::result_element T, internal::result_element U >
         requires result_type< std::pair< T, U > >
      [[nodiscard]] auto pair() const
      {
         return as< std::pair< T, U > >();
      }

      template< internal::result_element... Ts >
         requires result_type< std::tuple< Ts... > >
      [[nodiscard]] auto tuple() const
      {
         return as< std::tuple< Ts... > >();
      }

      auto at( const std::size_t column ) const -> field;
      auto operator[]( const std::size_t column ) const noexcept -> field;

      template< text_type T >
      auto at( T&& in_name ) const -> field;
      template< text_type T >
      auto operator[]( T&& in_name ) const -> field;
   };

   class field final
   {
   public:
      auto name() const -> std::string;
      auto type() const -> oid;
      auto type_modifier() const -> int;
      auto table() const -> oid;
      auto table_column() const -> int;
      auto index() const -> std::size_t;

      bool is_null() const;
      auto size() const -> std::size_t;
      auto view() const -> std::string_view;
      auto get() const -> const char*;

      template< typename T >
      auto as() const -> T;

      template< internal::optional_result_for< row > T >
         requires( result_traits_size< T > == 1 )
      auto optional() const
      {
         return as< std::optional< T > >();
      }

      auto operator==( null_t ) const -> bool;
   };
}
```

## Non-Query Results

For both queries and other commands, `command_tag()` copies PostgreSQL's command completion tag into an owning `std::string`. It is safe to call on a temporary result.
For example, an update can return `"UPDATE 3"` as its tag, `result_status::command_ok` as its libpq status and `3` from `rows_affected()`.
Check `has_rows_affected()` before requesting the count if the command might omit it. Without a count, `rows_affected()` throws `std::logic_error`.

```c++
auto tao::pq::result::status() const noexcept -> tao::pq::result_status;
auto tao::pq::result::command_tag() const -> std::string;
bool tao::pq::result::has_rows_affected() const noexcept;
auto tao::pq::result::rows_affected() const -> std::size_t;
```

When libpq supplies no tag, `command_tag()` returns an empty string. This occurs for pipeline synchronization points and can occur during [streaming](Transaction.md#streaming-query-results).
A partial final chunk can carry the tag while the following empty result has none. Always consume the stream through its final result, even if a chunk already has a tag.

## Query Results

[Query results➚](https://www.postgresql.org/docs/current/queries-overview.html) are immutable data sets that support repeated iteration and random access. [Assignment](#copying-moving-and-assigning-results) replaces which data set the C++ object represents.

### Ranges and views

Include `<ranges>` for standard view adaptors and `<algorithm>` for range algorithms.
Choose a range according to what you want to traverse and how long you need the data.

| Range | Traversal | What must stay valid |
|---|---|---|
| `result` | Rows in memory, in any order | Keep the result alive and unchanged while using its rows, fields or iterators. |
| `row` or a slice | Fields in any order | Keep the original result alive and unchanged. Field iterators can outlive the row or slice. |
| [`result::iter<T...>()`](#typed-iteration) | Converted values on demand, in any order | Keep the result alive and unchanged. Iterators also need the typed view. |
| [`table_reader`](Bulk-Transfer.md#range-adaptors-and-copy-consumption) | Single pass over COPY rows | Keep the reader alive. Starting or advancing iteration can block and invalidates the previous row. |
| [`table_reader::iter<T...>()`](Bulk-Transfer.md#typed-copy-iteration) | Single pass with conversion on demand | Keep the reader and typed view alive for iterators. Finish using borrowed values before the next read. |
| [`table_row`](Bulk-Transfer.md#reading-rows) or a slice | Fields of the current COPY row in any order | Finish using fields, iterators and borrowed values before the next read, cancellation or reader destruction. |

Adapting a result with `std::views::take` or `std::views::drop` only selects among rows already received.
Use SQL to limit how many rows PostgreSQL sends. For incremental retrieval, use [single-row or chunked mode](Transaction.md#streaming-query-results).

### Row and field iterators

Both `result` and `row` are read-only, sized C++23 random-access ranges. Their public `const_iterator` types yield `row` and `field` views respectively.
Both `row` and `field` are final, copyable views. Obtain them through result and row accessors or iterators.
Use `std::swap` to exchange two row views without throwing.
To add behavior, store a view as a member. Copying it borrows the same data and does not extend the lifetime of the result.
Dereferencing, indexing and advancing an iterator take constant time. They do not allocate, copy database values or increment reference counts.

For `result`, `row` and [`table_row`](Bulk-Transfer.md), `iterator` is an alias for `const_iterator` because all three ranges are read-only.
Both `reference` and `const_reference` name the same type as `value_type` because dereferencing returns a view by value.
The unsigned `size_type` counts elements and the signed `difference_type` represents the distance between iterators.

Use `rbegin()` and `rend()` to traverse rows or fields in reverse order. The read-only aliases `reverse_iterator` and `const_reverse_iterator` are identical, and `crbegin()` and `crend()` return the same iterators.
For a nonempty result, `result.rbegin()->get< int >( 0 )` reads the first column of the last row as an integer.
Reverse iterators support constant-time indexing. Their `base()` returns the forward iterator immediately after the referenced element.
Prefer the member functions for reverse traversal. On older libc++ versions, `std::reverse_iterator` can access the wrong element through `operator->` for iterators that return views by value.

Both `row` and `table_row` model `std::ranges::view` and `std::ranges::borrowed_range`.
Here `borrowed_range` means iterators can outlive the row object. It does not extend the lifetime of the underlying storage.
Range adaptors can copy the row coordinates, and algorithms such as `std::ranges::find_if` can return a field iterator from a temporary slice.

```c++
const auto it = std::ranges::find_if( row.slice( 1, 3 ), []( const auto& field ) { return field.is_null(); } );
```

**Lifetime.** Keep the original result alive and unchanged while using its iterators, rows or fields.
Each field and field iterator stores a copy of the lightweight row or slice view and borrows the data from the result.
Destroying or reassigning the source row or slice leaves those copies valid. A field's `index()` stays relative to the view that produced it.

```c++
const auto result = connection->execute( "VALUES (1, 2), (3, 4)" );
auto it = result.begin();
const auto first = *it;
++it;
const auto a = first.get< int >( 0 );  // 1
const auto b = it->get< int >( 0 );     // 3
const auto last = result.end()[ -1 ];  // the second row
```

`*it` and `it[n]` return views by value. Use `auto` or `const auto&` in loops. Code that bound `auto&` to `*it` needs to change.
A reference bound directly to `*result.begin()` extends the row view's lifetime. Advancing the iterator leaves the saved view unchanged.
`it->member` uses a temporary proxy valid through the full expression.

The C++23 iterator concept is `std::random_access_iterator`. The legacy `iterator_category` is `std::input_iterator_tag` because dereferencing yields a value.
Use `std::ranges::distance` or subtract iterators for constant-time distances, and use `std::ranges::prev` for backward traversal.

### Typed iteration

Use `iter<T>()` to convert each row to `T` on demand. With two or more types, `iter<T, U, ...>()` is shorthand for `iter<std::tuple<T, U, ...>>()`.
For example, `rows.iter< const int, std::string >()` yields `std::tuple< const int, std::string >` values.
With a single type, `T` itself must be a result type. Use `iter<int>()` for integers or `iter<std::tuple<const int>>()` for one-element tuples with a const member.
For a blocking COPY stream, [`table_reader::iter()`](Bulk-Transfer.md#typed-copy-iteration) uses the same syntax. Starting or advancing that view reads from the stream and can block.

```c++
const auto rows = connection->execute( "SELECT id, name, age FROM users ORDER BY id" );
for( const auto& [ id, name, age ] : rows.iter< int, std::string_view, std::optional< int > >() ) {
   // Use id, name and age here.
}
```

Dereferencing and indexing return exactly what [`row::as<T>()`](#row-data-conversion) returns, including references and top-level `const` or `volatile` on class values.
You can use a scalar, a pair, a tuple, an enabled aggregate or a type with custom [result traits](Result-Type-Conversion.md).
Each type can consume multiple columns. For example, if `user` consumes the first two columns, `rows.iter< user, std::optional< int > >()` produces a tuple containing a user and their optional age.

The view checks the total column count **when you call `iter()`**, even for an empty result. A mismatch throws `tao::pq::result_error`.
Creating the view, advancing its iterators and asking for its size perform no value conversions.
Dereferencing or indexing converts just that row. Repeating the access repeats the conversion.
A bad value can throw `tao::pq::conversion_error` at that point. Exceptions from custom conversions propagate unchanged. The result remains available after either failure.

The returned `std::views::transform` view is a sized, common, random-access range and supports const iteration.
Use standard range adaptors to select which rows to convert.

```c++
const auto rows = connection->execute( "SELECT id FROM users ORDER BY id" );
const auto ids = rows.iter< int >();
for( const int id : ids | std::views::reverse | std::views::take( 10 ) ) {
   // Visit up to ten IDs in descending order.
}
```

**Lifetime.** The view borrows the original result. Keep that result alive and unchanged for the view and for values that borrow its storage, such as `std::string_view`.
Calling `iter()` on a temporary result is rejected even for `int`, since the view needs the result later.
Keep the view itself alive while using its iterators. A range-based loop keeps a temporary view alive through the loop.

```c++
const auto rows = connection->execute( "SELECT 42" );
const auto ids = rows.iter< int >();
auto it = ids.begin();                    // Valid while ids and rows live.
// auto bad = rows.iter< int >().begin(); // The temporary view would expire here.
```

Skipping rows by position can avoid a conversion entirely. A filter on converted values must dereference the view to test each candidate and can convert a matching row again when you read it.

```c++
const auto rows = connection->execute( "VALUES ('1'), ('reject'), ('3')" );
const auto numbers = rows.iter< int >();
const auto last = numbers | std::views::drop( 2 );
const int three = last.front();     // Skips 'reject' without converting it.
const int one = numbers.front();    // The original range is still available.
```

Use [`vector<T>()`](#container-conversions) to convert and store all values at once. Choose an owning type such as `std::string` if the values must outlive the result.

#### Custom conversions returning references

If you register a [reference result type](Result-Type-Conversion.md#references-in-result-types), both `result::iter<T>()` and [`table_reader::iter<T>()`](Bulk-Transfer.md#typed-copy-iteration) yield the original reference.
For example, suppose `tao::pq::result_traits<const widget&>` uses the ID in each row to look up a widget in an application registry.
Keep the referenced widgets alive at stable addresses while using the references. This example uses `<concepts>`, `<ranges>` and `<iostream>`.

```c++
const auto widgets = rows.iter< const widget& >();
static_assert( std::same_as< std::ranges::range_reference_t< decltype( widgets ) >, const widget& > );
static_assert( std::same_as< std::ranges::range_value_t< decltype( widgets ) >, widget > );

for( const auto& item : widgets ) {
   std::cout << item.name << '\n';
}
```

**Migration.** Earlier versions copied or moved the referenced object on dereference. A mutable reference now lets you modify the original object, and moving from an rvalue reference can consume it.
If you relied on a copy, use `for( auto item : widgets )` for a copyable widget. The view does not cache the conversion or extend the object's lifetime.

### Collecting a view with `std::ranges::to`

Use C++23 `std::ranges::to` to collect the output of a range pipeline. Include `<ranges>` and `<vector>`.
Check for `__cpp_lib_ranges_to_container >= 202202L` in `<version>` if you support multiple standard libraries.

For example, select the even IDs from a result you already have.

```c++
const auto rows = connection->execute( "SELECT generate_series(1, 6) ORDER BY 1" );
const auto ids = rows.iter< int >()
                 | std::views::filter( []( int id ) { return id % 2 == 0; } )
                 | std::ranges::to< std::vector >();  // { 2, 4, 6 }
```

`iter<int>()` checks the column count immediately. `std::ranges::to` traverses the view and builds a `std::vector<int>`.
The vector owns its integers. Collecting `std::string_view` values instead would still [borrow the result](#ranges-and-views).
For [COPY streams](Bulk-Transfer.md#range-adaptors-and-copy-consumption), borrowed values expire as the reader advances.

If your standard library lacks `std::ranges::to`, iterate over the filtered view and call `push_back()` for each ID.
To collect every ID directly, use `rows.vector<int>()`.

### Basics

You can query the container's size, i.e. the number of rows it contains, by calling the `size()`-method.
The `empty()`-method returns whether the container has zero rows.
The row count is independent of the column count. For example, `SELECT FROM generate_series(1, 3)` returns three rows, each with an empty field range.

```c++
bool tao::pq::result::empty() const noexcept;
auto tao::pq::result::size() const noexcept -> std::size_t;
```

The number of columns, column order, and the column name is the same for all rows of a result set.
You can query the number of columns by calling the `columns()`-method.
The column name can be retrieved using the `name()`-method, and the column index using the `index()`-method.
Column names passed to `result::index()`, `row::index()`, `row::at()` and `row::operator[]` follow the [text argument rules](Statement.md#text-arguments).
Invalid text throws `std::invalid_argument`. A valid name that cannot be found throws `std::out_of_range`.

```c++
auto tao::pq::result::columns() const -> std::size_t;
auto tao::pq::result::name( std::size_t column ) const -> std::string;
template< tao::pq::text_type T >
auto tao::pq::result::index( T&& name ) const -> std::size_t;
```

Direct access to the data is provided by the `is_null()`- and `get()`-methods.
`get()` borrows the zero-terminated text from the result and throws `tao::pq::conversion_error` for SQL NULL.

```c++
bool tao::pq::result::is_null( std::size_t row, std::size_t column ) const;
auto tao::pq::result::get( std::size_t row, std::size_t column ) const& -> const char*;
```

### Prepared Statement Parameters

On a result from [`connection::describe()`](Connection.md#describing-prepared-statements), `parameters()` returns the number of input parameters.
`parameter_type(i)` returns the [PostgreSQL type OID](#postgresql-type-oids) resolved by the server, including types inferred from the SQL and user-defined types.
Indices start at zero, so `parameter_type(0)` describes `$1`. An index greater than or equal to `parameters()` throws `std::out_of_range`.

A successful description has status `result_status::command_ok`, size zero and no affected row count.
Use [column metadata](#column-metadata) to inspect the expected output independently of the input parameters.
On ordinary execution results, `parameters()` returns zero even if the command used parameters. Only a description supplies input metadata.

### Column Metadata

Inspect [libpq column metadata](https://www.postgresql.org/docs/17/libpq-exec.html#LIBPQ-EXEC-SELECT-INFO) directly on a result, even when it has no rows.
The same accessors work on rows and fields. They return values, perform no catalog queries and do not affect type conversion.

| Result or row | Field | Return type | Meaning |
|---|---|---|---|
| `type(i)` | `type()` | `tao::pq::oid` | PostgreSQL type OID, including for SQL NULL |
| `type_modifier(i)` | `type_modifier()` | `int` | Raw type-specific modifier, or `-1` when unavailable |
| `table(i)` | `table()` | `tao::pq::oid` | Originating table OID, or `tao::pq::oid::invalid` when unavailable |
| `table_column(i)` | `table_column()` | `int` | PostgreSQL attribute number in that table, or `0` when unavailable |

The index `i` starts at zero and is relative to the current slice. An invalid index throws `std::out_of_range`.
Ordinary table attribute numbers start at one and can have gaps after columns are dropped. Aliasing a table column changes its result name but preserves its origin. Computed expressions generally have no reported origin.

```c++
const auto rows = connection->execute( "SELECT name AS alias, upper(name) FROM users WHERE FALSE" );
const auto source = rows.table( 0 );  // OID of users for a direct table reference.
const auto derived = rows.table( 1 );  // tao::pq::oid::invalid
```

### PostgreSQL Type OIDs

`tao::pq::oid` represents a PostgreSQL object identifier. Compare the value returned by `type()` with the built-in type names in [`oid.hpp`](../include/tao/pq/oid.hpp).
The same C++ type also represents table and [large object](Large-Object.md) identifiers. Only interpret the named type constants when inspecting a type OID.
`oid::invalid` is zero. `oid::oid` identifies PostgreSQL's SQL type `oid`.
You can [bind an identifier](Parameter-Type-Conversion.md#object-identifier-parameters) and [read it back](Result-Type-Conversion.md#object-identifier-results) directly, including identifiers without a named constant.

Stream insertion, `std::format` and `std::format_to` format an OID as an unsigned integer, with decimal output by default.
An OID alone cannot tell you whether it identifies a type, a table or a large object. Formatting preserves the numeric value in every case and performs no catalog lookup.
Include `<tao/pq/oid.hpp>` or `<tao/pq.hpp>` to use standard integer format specifications and stream manipulators.

```c++
using tao::pq::oid;
const auto ids = std::format( "{}, {}, {}", oid::invalid, oid::int4,
                              static_cast< oid >( 123456 ) );  // "0, 23, 123456"
const auto padded = std::format( "{:06}", oid::int4 );  // "000023"
std::cout << std::hex << std::showbase << oid::int4;  // 0x17
```

```c++
const auto rows = connection->execute( "SELECT ARRAY[1, 2, 3]" );
if( rows.type( 0 ) == tao::pq::oid::int4_array ) {
   const auto values = rows.as< std::vector< int > >();
}
```

Use `builtin_type_name()` when you know an OID identifies a type, for example when inspecting `field.type()`.
It is available in `<tao/pq/oid.hpp>` and `<tao/pq.hpp>`.

```c++
[[nodiscard]] constexpr auto tao::pq::builtin_type_name( tao::pq::oid type ) noexcept
   -> std::string_view;
```

For each built-in type listed below, the function returns the exact [`pg_catalog.pg_type.typname`](https://www.postgresql.org/docs/current/catalog-pg-type.html).
For example, SQL `integer` maps to `int4`, `character(n)` to `bpchar` and `timestamp with time zone` to `timestamptz`.
The C++ enumerator `boolean` maps to `bool`. Array names have a leading underscore.

```c++
using tao::pq::oid;
static_assert( tao::pq::builtin_type_name( oid::boolean ) == "bool" );
static_assert( tao::pq::builtin_type_name( oid::int4_array ) == "_int4" );

const auto type = field.type();
const auto name = tao::pq::builtin_type_name( type );
const auto label = name.empty() ? std::format( "{}", type )
                                : std::format( "{} ({})", name, type );  // e.g. "int4 (23)"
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

#### Built-in array and element types

Use `builtin_array_type()` to find the array OID for an element type and `builtin_element_type()` to go in the opposite direction.
Both functions are available in `<tao/pq/oid.hpp>` and `<tao/pq.hpp>`. They take and return OIDs by value, never allocate and never contact the server.

```c++
using tao::pq::oid;
static_assert( tao::pq::builtin_array_type( oid::int4 ) == oid::int4_array );
static_assert( tao::pq::builtin_element_type( oid::int4_array ) == oid::int4 );

const auto rows = connection->execute( "SELECT ARRAY[[1,2],[3,4]]" );
const auto element = tao::pq::builtin_element_type( rows.type( 0 ) );  // oid::int4
```

PostgreSQL uses the same array OID for every dimension. The element of an `integer[][]` value is still `integer`.
Calling `builtin_array_type()` on an array therefore returns `oid::invalid`.
Likewise, `builtin_element_type()` returns `oid::invalid` for any non-array type, including `name`, `bytea`, ranges and multiranges.

Both functions return `oid::invalid` for `oid::invalid` and any OID outside the listed pairs.
For extension or user-defined types, consult [`pg_catalog.pg_type`](https://www.postgresql.org/docs/current/catalog-pg-type.html) on the server.
taoPQ uses `builtin_array_type()` to [type array parameters](Parameter-Type-Conversion.md#array-parameter-types) when the scalar traits supply a known compile-time OID.

### Row Access

You can iterate over the container's elements, the rows, with the usual methods.
This is what the `begin()`- and `end()`-methods are for, also allowing for the convenient use of [range-based for loops➚](https://en.cppreference.com/w/cpp/language/range-for).

```c++
auto tao::pq::result::begin() const& noexcept -> tao::pq::result::const_iterator;
auto tao::pq::result::end() const& noexcept -> tao::pq::result::const_iterator;
```

The identical `cbegin()`- and `cend()`-methods are provided for completeness.

Here's an example of how to iterate all rows:

```c++
const tao::pq::result result = ...;
for( const auto& row : result ) {
   // use row to access your data
}
```

or more traditionally:

```c++
const tao::pq::result result = ...;
for( auto it = std::begin( result ); it != std::end( result ); ++it ) {
   // use *it to access your row's data
}
```

Alternatively, you can use an index to access the rows.

```c++
const tao::pq::result result = ...;
for( std::size_t i = 0; i < result.size(); ++i ) {
   // use result[ i ] or result.at( i ) to access your row's data
}
```

This is enabled by the accessors `at()` and `operator[]`.

```c++
auto tao::pq::result::at( std::size_t index ) const& -> tao::pq::row;
auto tao::pq::result::operator[]( std::size_t index ) const& noexcept -> tao::pq::row;
```

More conversion methods will be discussed later, after we have covered the basics for rows and fields.

### Field Access

Given a row, you can query information about the fields with the same methods as for the result itself.

```c++
auto tao::pq::row::columns() const -> std::size_t;
auto tao::pq::row::name( std::size_t column ) const -> std::string;
template< tao::pq::text_type T >
auto tao::pq::row::index( T&& name ) const -> std::size_t;
```

Direct access to the data is provided by the `is_null()`- and `get()`-methods.
`get()` returns a non-null pointer into the result or throws `tao::pq::conversion_error` for SQL NULL, just like [COPY row access](Bulk-Transfer.md#sql-null-and-field-text).

```c++
bool tao::pq::row::is_null( std::size_t column ) const;
auto tao::pq::row::get( std::size_t column ) const -> const char*;
```

You can iterate over the row's elements, the fields, with the usual methods.
This is what the `begin()`- and `end()`-methods are for, also allowing for the convenient use of [range-based for loops➚](https://en.cppreference.com/w/cpp/language/range-for).

```c++
auto tao::pq::row::begin() const -> tao::pq::row::const_iterator;
auto tao::pq::row::end() const -> tao::pq::row::const_iterator;
```

The identical `cbegin()`- and `cend()`-methods are provided for completeness.

Here's an example of how to iterate all fields:

```c++
const tao::pq::result result = ...;
for( const auto& row : result ) {
   for( const auto& field : row ) {
      // use field to access your data
   }
}
```

or more traditionally:

```c++
const tao::pq::result result = ...;
for( auto it = std::begin( result ); it != std::end( result ); ++it ) {
   for( auto jt = std::begin( *it ); jt != std::end( *it ); ++jt ) {
      // use *jt to access your field's data
   }
}
```

Alternatively, you can use an index to access the fields.

```c++
const tao::pq::result result = ...;
for( std::size_t i = 0; i < result.size(); ++i ) {
   for( std::size_t j = 0; j < result[ i ].columns(); ++j ) {
      // use result[ i ][ j ] or result.at( i ).at( j ) to access your field's data
   }
}
```

This is enabled by the accessors `at()` and `operator[]`.

```c++
auto tao::pq::row::at( std::size_t index ) const -> tao::pq::field;
auto tao::pq::row::operator[]( std::size_t index ) const noexcept -> tao::pq::field;

template< tao::pq::text_type T >
auto tao::pq::row::at( T&& name ) const -> tao::pq::field;

template< tao::pq::text_type T >
auto tao::pq::row::operator[]( T&& name ) const -> tao::pq::field;
```

For example, `row[ 0 ]` selects the first column and `row[ "email" ]` looks up the column named `email`.
The name is needed only during lookup. The resulting field still borrows its data from the result.

More conversion methods will be discussed later, after we have covered the basics for fields.

### Fields

You can query a field's name by calling the `name()`-method.

```c++
auto tao::pq::field::name() const -> std::string;
```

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
bool tao::pq::field::is_null() const;
auto tao::pq::field::size() const -> std::size_t;
auto tao::pq::field::view() const -> std::string_view;
auto tao::pq::field::get() const -> const char*;
```

`size()` counts bytes excluding the terminating NUL. For `bytea` it measures the returned text representation before decoding.
Both SQL NULL and empty text have size zero. Use `is_null()` to distinguish them. For SQL NULL, `view()` and `get()` throw `tao::pq::conversion_error`.

`view()` uses the length supplied by libpq and borrows the same storage as `get()`. Keep the [result alive](#temporary-results-and-borrowing) while using either value. The row and field objects can be temporary.

```c++
const auto rows = connection->execute( "SELECT 'Ada'::text" );
const auto name = rows[ 0 ][ 0 ].view();  // Borrows three bytes from rows.
```

## Field Data Conversion

A field can be converted to any data type `T` that is a single field wide,
meaning that `tao::pq::result_traits_size< T >` yields 1.
This is the case for `const char*`, `std::string`, `int`, etc.

To convert a field to the data type you want, you can use the `as()`-method.

```c++
template< typename T >
auto tao::pq::field::as() const -> T;
```

The conversion is handled by the `tao::pq::result_traits` class template, which is documented in the [result type conversion](Result-Type-Conversion.md) chapter.

`field.optional<T>()` is shorthand for `field.as<std::optional<T>>()` when `T` and `std::optional<T>` each consume one column.
The [optional result requirements](Result-Type-Conversion.md#optional-result-requirements) apply to both fields and rows.

## Row Data Conversion

`row.as<T>()` converts the entire row or slice. `row.get<T>(column)` starts at the given column and reads as many columns as `T` consumes.
The [conversion traits](Result-Type-Conversion.md#checking-conversion-support) determine which types you can read.

`row.optional<T>()`, `row.pair<T, U>()` and `row.tuple<Ts...>()` require the corresponding optional, pair or tuple to be a valid result type.
The same applies to field optionals, result pairs and tuples, and the tuple produced by [multi-argument iteration](#typed-iteration).
The [pair and tuple shortcuts](Result-Type-Conversion.md#stdpair-t-u-) preserve top-level `const` and `volatile` on value elements and reject reference elements.
An empty tuple is unsupported. A value that cannot be copied or moved may still work with `as<T>()` even when it cannot be stored in a wrapper.

`result.optional<T>()` handles [zero or one row](#expected-rows-and-columns) and constructs the optional from the converted `T`.
The [row and field helpers](Result-Type-Conversion.md#optional-result-requirements) use the registered conversion for `std::optional<T>`, which can support additional types.

## Container conversions

`result.as_container<C>()` converts each row to `C::value_type` and inserts it into a new container.
`vector<T>()` and `map<K, V>()` are shortcuts for `as_container<std::vector<T>>()` and `as_container<std::map<K, V>>()`.
Both shortcuts forward all template arguments to the container type, including custom comparators and allocators where applicable.
To filter or transform rows before storing them, see [collecting a view with `std::ranges::to`](#collecting-a-view-with-stdrangesto).

The shortcuts check the element, key and mapped types before instantiating the standard container.

* `vector<T>()` requires a complete, non-abstract object type without top-level `const` or `volatile`. For example, `rows.vector< const char* >()` can borrow text from a [named result](#temporary-results-and-borrowing).
* `map<K, V>()` requires complete, non-abstract object types for `K` and `V`. A custom conversion for the entire `std::pair< const K, V >` also allows a reference as `V`.
  The [built-in pair conversion](Result-Type-Conversion.md#stdpair-t-u-) rejects references. A custom conversion can supply the pair even when the key or mapped value has no separate conversion.

In generic code, use a dependent `requires` expression to check whether a shortcut accepts an element type.
When using `as_container<C>()` directly, supply a valid container type. Invalid allocator or comparator arguments can still cause compilation errors with either API.

```c++
#include <array>
#include <deque>

template< typename T >
concept query_vector = requires( const tao::pq::result& rows ) {
   rows.vector< T >();
};

static_assert( query_vector< int > );
static_assert( !query_vector< const int > );
static_assert( !query_vector< int& > );

template< typename C >
concept query_container = requires( const tao::pq::result& rows ) {
   rows.as_container< C >();
};

static_assert( query_container< std::deque< int > > );
static_assert( !query_container< std::array< int, 3 > > );
```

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

The caller owns the returned container. Borrowed elements still refer to the original result, so keep it alive and follow the [rules for temporary results](#temporary-results-and-borrowing).

### Migrating container conversions

The following shortcuts have been removed from both `result` and the blocking [`table_reader`](Bulk-Transfer.md).
Include the standard header for your container and pass its full type to `as_container()`. Keep any additional template arguments inside the container type.

| Removed call | Replacement | Header |
| --- | --- | --- |
| `r.list<T>()` | `r.as_container<std::list<T>>()` | `<list>` |
| `r.set<T>()` | `r.as_container<std::set<T>>()` | `<set>` |
| `r.multiset<T>()` | `r.as_container<std::multiset<T>>()` | `<set>` |
| `r.unordered_set<T>()` | `r.as_container<std::unordered_set<T>>()` | `<unordered_set>` |
| `r.unordered_multiset<T>()` | `r.as_container<std::unordered_multiset<T>>()` | `<unordered_set>` |
| `r.multimap<K, V>()` | `r.as_container<std::multimap<K, V>>()` | `<map>` |
| `r.unordered_map<K, V>()` | `r.as_container<std::unordered_map<K, V>>()` | `<unordered_map>` |
| `r.unordered_multimap<K, V>()` | `r.as_container<std::unordered_multimap<K, V>>()` | `<unordered_map>` |

Using the same container preserves its ordering and duplicate handling. For example, `std::multimap` retains every row with the same key, while `map()` keeps only the first.
These changes apply to collecting rows. [PostgreSQL array conversion](Result-Type-Conversion.md) with `as<T>()` is unchanged.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
