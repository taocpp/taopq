# Result Type Conversion

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use [result and row operations](Result.md#synopsis) such as `row.as<T>()` to read PostgreSQL values as C++ types.

For a single row, choose a C++ type for each column. With an [open connection](Connection.md#creating-a-connection), this reads an owned name and a nullable age.

```c++
const auto result = connection->execute(
   "SELECT 'Ada', NULL::integer" );
const auto [ name, age ] =
   result.pair< std::string, std::optional< int > >();
```

`name` is `"Ada"` and `age` is empty. For a query that can also return no row, see [composing optional results](#composing-optional-results).

Choose a [built-in type](#built-in-types), [register an aggregate](#aggregates) or [define a conversion](#custom-data-types). For a failed conversion, [find the row and column](#find-the-failing-row).

<a name="fundamental-types"></a>

## Built-in types

### Scalars and nullable values

| Value to read | C++ result type |
|---|---|
| Boolean | `bool` |
| One non-NUL ASCII character | `char` |
| Integer | `signed char`, `unsigned char`, and the signed and unsigned forms of `short`, `int`, `long` and `long long` |
| [Floating-point number](#floating-point-results) | `float`, `double`, `long double` |
| Text to keep | `std::string` |
| [Borrowed text](#self-contained-and-borrowed-results) | `std::string_view` or `const char*` |
| [Nullable value](#stdoptional-t-) | `std::optional<T>` |
| [Object identifier](#object-identifier-results) | `tao::pq::oid` |
| [Date, time or interval](Chrono.md) | Supported `std::chrono` types |

Conversion to `char` requires exactly one byte in the range `0x01` through `0x7f`.
For example, converting `é` to `char` throws `tao::pq::conversion_error`. Use `std::string` to retain the complete UTF-8 character.

### Buffers, arrays and multiple columns

| Value to read | C++ result type |
|---|---|
| [Binary data](Binary-Data.md#receiving-binary-data) | `tao::pq::binary` (`std::vector<std::byte>`) |
| [Array](#array-syntax-and-dimensions) | `std::vector`, `std::list`, `std::set` or `std::unordered_set` of [self-contained elements](#array-result-containers). Vectors of `std::byte` are excluded from array conversion. |
| Multiple columns | [`std::pair`](#stdpair-t-u-), a [nonempty tuple](#stdtuple-ts-) or a [registered aggregate](#aggregates) |

## Conversion errors

Built-in conversions throw [`tao::pq::conversion_error`](Error-Handling.md#result-errors) when the requested type cannot represent a value.
Examples include invalid boolean or character values, invalid numbers, integer range errors, [floating-point overflow or underflow to zero](#floating-point-results), malformed hexadecimal BYTEA values and invalid arrays.
Reading SQL NULL through a direct conversion without `result_traits<T>::null()` also throws. Use [`std::optional<T>`](#stdoptional-t-) for nullable values. A malformed non-null value still throws.

### Find the failing row

Keep the result in a named variable so you can inspect the original row without repeating the query.
Use `e.diagnostics` to locate the field and `e.what()` to explain the failure.

This excerpt from `main()` assumes an open `connection` and an `order_id`. Each item has a non-null product code (`sku`) and an integer `quantity`.
The application expects unsigned quantities. If a quantity is negative, the handler reads the product code from the same row.
[Check for sensitive data](Error-Handling.md#reporting-errors) before sharing the output or logging it in production.

```c++
const auto rows = connection->execute(
   "SELECT sku, quantity FROM order_items "
   "WHERE order_id = $1 ORDER BY sku",
   order_id );

using item = std::pair< std::string, unsigned >;
std::vector< item > items;
try {
   items = rows.vector< item >();
}
catch( const tao::pq::conversion_error& e ) {
   const auto& d = e.diagnostics;
   if( d.row && d.column == 1 ) {
      const auto sku =
         rows.at( *d.row ).get< std::string_view >( 0 );
      std::cerr << "SKU " << sku << ", ";
   }
   std::cerr << e.what() << '\n';
   return EXIT_FAILURE;
}
```

Positions start at zero. The test `if( d.row && d.column == 1 )` checks for a known row and the second column. It also works for row `0`.
If the second item has SKU `B` and quantity `-1`, the handler can print the following message.

```text
SKU B, row 1, column 1 ('quantity'): cannot convert '-1' to unsigned int: unexpected minus sign
```

### Diagnostic fields

<details class="custom-block details">
<summary>Members and defaults of <code>conversion_diagnostics</code></summary>

```c++
struct conversion_diagnostics
{
   // Zero-based positions in the current result and the full, unsliced row.
   std::optional< std::size_t > row = std::nullopt;
   std::optional< std::size_t > column = std::nullopt;
   std::optional< std::string > column_name = std::nullopt;

   // Zero-based input positions, outermost dimension first.
   std::vector< std::size_t > array_indices{};
};
```

</details>

`conversion_error::diagnostics` is a public member of type `tao::pq::conversion_diagnostics`.
Include `<tao/pq/exception.hpp>` to catch the exception or `<tao/pq/conversion_diagnostics.hpp>` for the aggregate alone. Both are available from `<tao/pq.hpp>`.
The exception owns its diagnostics and retains no result, COPY reader or connection.
Copy `e.diagnostics` to keep the fields after the handler returns. Copying the fields or the exception can allocate and throw.

| Member | Type | Meaning |
| --- | --- | --- |
| `row` | `std::optional<std::size_t>` | Zero-based row in the current result. |
| `column` | `std::optional<std::size_t>` | Zero-based column in the full row, even inside a slice or a nested aggregate. |
| `column_name` | `std::optional<std::string>` | Column name as returned by the query, including any alias. |
| `array_indices` | `std::vector<std::size_t>` | Zero-based input positions, outermost dimension first. Empty when no element is identified. |

Array positions follow input order regardless of PostgreSQL lower bounds or duplicate removal in a set.
When reading nested vectors of integers, the parser reports as much of the position as it can identify.

* For `{{1,2},{bad,4}}`, `{ 1, 0 }` identifies `bad` in the second subarray.
* For `{{1},{2,3}}`, `{ 1 }` identifies the subarray with the wrong length.
* For `[oops]={1}`, `array_indices` is empty because parsing the bounds failed before the first element.

Only `what()` describes the reason for the failure. It can also include the target type and a preview of up to 64 input bytes.
Numeric messages distinguish invalid input, trailing characters and values outside the target type's range.
Wording and type names can vary. Use the exception type and structured fields for error handling.

### After a conversion failure

A result conversion can fail after a write succeeds. [Check the outcome before repeating a command](Error-Handling.md#retry-decisions).
For built-in conversion failures, the available fields and recovery steps depend on the input. All four sources can report array indices.

| Input | Field information | What you can still inspect |
|---|---|---|
| [Query result](Result.md#row-data-conversion) | Row, column and column name | A retained result still contains the original rows. You can try another conversion. |
| [Streamed result](Transaction.md#streaming-query-results) | Row within this chunk, column and column name. In single-row mode the row is always `0`. | Inspect the retained result. Finish the pending response before reusing the connection. |
| [Text COPY](Bulk-Transfer.md#recovering-from-read-errors) | Column number only | Inspect `reader.row()` before the next read, drain or cancellation. Follow the [blocking](Bulk-Transfer.md#finishing-a-transfer) or [nonblocking](Nonblocking-COPY.md#reading-without-waiting) reader's completion rules. |
| Direct call to `result_traits<T>::from(text)` | All three optional members are empty | Inspect the original input if you kept it. |

### Errors in custom conversions

Prefer a typed [`from_taopq()`](#from_taopq) argument when a built-in conversion already does what you need.
For example, with `from_taopq(int)`, taoPQ parses the integer before calling your function. If parsing fails, the exception includes the available field and array positions.
If your code calls `result_traits<int>::from(text)` itself, the exception carries no positions from the surrounding field or array.

Exceptions thrown by your own `result_traits<T>` or `from_taopq()` propagate unchanged.
You can throw `tao::pq::conversion_error` or a subclass to use the same handlers as built-in conversions.
taoPQ preserves any diagnostics you supply and leaves missing fields empty.

## Object identifier results

The specialization in `<tao/pq/result_traits.hpp>` reads one field into a self-contained `tao::pq::oid`.
It accepts decimal digits in the range 0 through 4294967295, including leading zeros and identifiers without a named enumerator.
An empty string, a sign, whitespace, trailing characters or overflow raises `tao::pq::conversion_error`.

Zero produces `tao::pq::oid::invalid`. SQL NULL raises `tao::pq::conversion_error` unless you request a nullable type such as `std::optional<tao::pq::oid>`.
These rules apply to both query results and text COPY.

Conversion uses the field text. To require an actual SQL `oid` column, check [the column type](Result.md#postgresql-type-oids) against `tao::pq::oid::oid`.
PostgreSQL [OID aliases](https://www.postgresql.org/docs/current/datatype-oid.html) such as `regclass` can display symbolic names. Cast to `oid` in SQL to obtain the numeric value.

```c++
const auto id = connection->execute(
   "SELECT $1::regclass::oid", "pg_catalog.pg_class" )
   .as< tao::pq::oid >();
```

taoPQ performs no catalog lookup. You can pass the returned value directly as an [object identifier parameter](Parameter-Type-Conversion.md#object-identifier-parameters).

## Floating-point results

Conversions to `float`, `double` and `long double` use a decimal point regardless of the application's locale.
The precision and range guarantees assume the default rounding mode (round to nearest). taoPQ leaves the rounding mode unchanged.
Overflow and underflow to zero throw `tao::pq::conversion_error`. A nonzero value rounded to a subnormal value or the smallest normal value remains valid.
Only a minus sign may precede the value. The exponent accepts either sign. Examples include `-1.25`, `.5`, `1.`, `1e+2` and `1e-2`.
The parser preserves negative zero. It accepts `inf`, `-inf`, `infinity`, `-infinity`, `nan` and `-nan` case-insensitively.
NaN payload syntax such as `nan()` or `nan(123)` throws `tao::pq::conversion_error`.
The same rules apply to individual fields, array elements and typed COPY rows.

The conversion must consume the entire value. Whitespace, decimal commas, hexadecimal input and trailing characters cause a `tao::pq::conversion_error`.
A leading `+` in `+1.25`, `+Infinity` or `+NaN` causes `tao::pq::conversion_error`. Remove the sign before conversion.

## Array delimiters

taoPQ selects the delimiter from the C++ element type. It defaults to a comma, so a PostgreSQL `text[]` value of `{a;b,c}` decodes to two strings, `"a;b"` and `"c"`.
For `box[]`, use an element type with a semicolon delimiter so that commas in coordinates stay inside each element.
The [array delimiter rules and example](Parameter-Type-Conversion.md#array-delimiters) apply in both directions. The delimiter must not occur in the unquoted `NULL` marker.
Converting to `std::vector< std::string >` always uses the delimiter configured for `std::string`, regardless of the SQL column type.

## Array syntax and dimensions

taoPQ reads PostgreSQL's text array output. A backslash escapes the next character in both quoted and unquoted elements.
For example, `{a\,b,"{c,d}"}` contains the two strings `a,b` and `{c,d}`.
Only an unquoted, unescaped `NULL` denotes SQL NULL. Use a nullable element type such as `std::optional< std::string >` to read it.

| Array text | Meaning |
|---|---|
| `{}` | An empty array at any requested nesting depth |
| `{""}` | One empty string |
| `{NULL,"NULL",N\ULL}` | One SQL NULL followed by two literal strings containing `NULL` |
| `{{a,b},{c,d}}` | Two rows of two elements each |

For a nonempty array, use one level of C++ containers per dimension.
For example, read `{{a,b},{c,d}}` as `std::vector< std::vector< std::string > >`.
All subarrays at the same depth must have the same number of elements. Each occurrence counts, even when the destination is a set that discards duplicates.

The parser throws `tao::pq::conversion_error` for malformed array syntax, including missing elements (`{a,,b}`), incomplete escapes, unmatched quotes, unexpected nesting, empty subarrays and unequal dimensions (`{{a},{b,c}}`).

### Array result containers

If a recognized container `C` represents one scalar, specialize `tao::pq::is_array_result<C>` as `false` before registering the conversion.
Otherwise the parser expects another array dimension and can bypass your scalar `result_traits<C>::from()`.
See [using a container as a scalar](Parameter-Type-Conversion.md#using-a-container-as-a-scalar) for the shared defaults, parameter overrides and a complete `bytea[]` example.

To decode one SQL array into a custom container `C`, specialize `tao::pq::is_array_result<C>` as `true` before using `C` as a result type.
See [`example::sum`](../test/integration/aggregate.cpp) for a container that consumes each element without storing it.

The following requirements apply at every dimension.

* `C` must have a default constructor, which can be explicit. For an empty array, taoPQ returns a default-constructed `C` without inserting any elements.
* taoPQ returns the populated container by value. `C&&` must be implicitly convertible to `C` by moving or copying.
* `C::value_type` must support a [direct conversion](#direct-and-row-conversions) and be [self-contained](#self-contained-and-borrowed-results).
* taoPQ passes each converted value directly to `c.push_back(value)` if available, otherwise to `c.insert(value)`. It ignores the return value.
  At least one call must be valid without an insertion hint. The container must not retain references to temporary elements or their input text.

For the built-in array containers with `std::allocator`, taoPQ applies the same [element construction check](Result.md#container-conversions) as for row collection.
For example, if `T` cannot be constructed from `T&&`, `tao::pq::result_type< std::vector< T > >` is false even when a single field can be converted directly to `T`.
A custom container can consume an immovable element by value. The constraints cannot check requirements inside operation bodies, such as allocator construction, comparison or hashing.

### Explicit array bounds

PostgreSQL includes a `[lower:upper]` prefix for each dimension when an array has a lower bound other than one.
taoPQ checks that the number of ranges matches the nesting depth and that each inclusive range matches the number of elements in that dimension.
Malformed bounds, reversed ranges and mismatched lengths throw `tao::pq::conversion_error`.

```c++
const auto result = connection->execute(
   "SELECT $1::int[]",
   "[-2:-1][0:1]={{10,20},{30,40}}" );

using matrix = std::vector< std::vector< int > >;
const auto values = result.as< matrix >();
// PostgreSQL element [-2][0] is values[0][0] (10).
// PostgreSQL element [-1][1] is values[1][1] (40).
```

The same conversion applies to COPY rows. Sequence containers preserve element order and discard the original subscripts.
Sending the container back as an array parameter uses PostgreSQL's default lower bound of one.
If you need to retain the original subscripts, select `array_lower(column, dimension)` alongside the array for each dimension.

## Self-contained and borrowed results

A conversion is *self-contained* if its return value remains valid after the input storage is released.
For example, `std::string` copies the text, while `std::string_view` and `const char*` borrow it.

For query results, the built-in conversions to `std::string_view` and `std::string` use the field length supplied by libpq, including inside `std::optional`.
Creating the view takes constant time. Copying the string takes time proportional to its length.
For [COPY fields](Bulk-Transfer.md#sql-null-and-field-text), both conversions scan for the terminating NUL.

> [!WARNING]
> Keep the query result alive and [unchanged](Result.md#copying-moving-and-assigning-results) for as long as you use any borrowed values, including those inside a container.
> Custom conversion code must also leave the result in place while reading it, even if it has a mutable reference to the same object.

Conversions called directly on [temporary results](Result.md#temporary-results-and-borrowing) require self-contained values. For container methods such as `vector()` and `map()`, this applies to the container's `value_type`.
You can also select a row or field with `operator[]` or `at()`. Conversions through that row or field can borrow data, so use any borrowed value before the full expression ends.
[Typed iteration](Result.md#typed-iteration) always requires a named result because the view borrows it for later conversions, even when each converted value is self-contained.

```c++
const auto rows = connection->execute(
   "SELECT name FROM users" );
// Each name borrows its storage from rows.
const auto names = rows.vector< std::string_view >();

const auto array = connection->execute(
   "SELECT ARRAY[$1, $2]", "Ada", "Grace" );
const auto values = array.as< std::vector< std::string > >();
```

These two conversions have different lifetime requirements.
`rows.vector<T>()` converts each row directly from the query result.
`array.as< std::vector< T > >()` decodes a single SQL array, using temporary storage for each element.
For that reason, SQL array elements must be self-contained even when you keep the original result alive.
This rule applies at every nesting level.
[Collecting COPY rows](Bulk-Transfer.md#reading-rows) also requires self-contained values.

Use the `tao::pq::self_contained_result_type<T>` concept to check that `T` is a result type whose conversion is self-contained.
Optionals, pairs, tuples and registered aggregates inherit this property when all their components are self-contained.

```c++
using owned_name = std::optional< std::string >;
using borrowed_name = std::pair< int, std::string_view >;

static_assert(
   tao::pq::self_contained_result_type< owned_name > );
static_assert(
   !tao::pq::self_contained_result_type< borrowed_name > );
```

### References in result types

A custom `result_traits<T>` can return a reference when `T` itself is a reference type.
Register the exact type you request, such as `const widget&`. Registering `widget` alone does not provide that conversion.
Both `as<T>()` and [typed iteration](Result.md#custom-conversions-returning-references) preserve the reference.
The referenced object must remain alive throughout use. Never return a reference to a temporary argument or to the row slice passed to the conversion.
For references into a [query result](Result.md#copying-moving-and-assigning-results) or the [current COPY row](Bulk-Transfer.md#typed-copy-iteration), follow the same lifetime rules as for borrowed text.

The built-in conversions for pairs, tuples and [registered aggregates](Aggregate-Support.md) reject reference elements and members at compile time.
This includes `T&`, `const T&` and `T&&`, even when the query result stays alive.
For example, converting a field to `std::string` creates a temporary string. A reference to it would dangle as soon as the conversion returns.
Wrapping such a type in an optional or another composite result cannot extend that lifetime.

```c++
using invalid = std::pair< int, const std::string& >;
static_assert( !tao::pq::result_type< invalid > );
static_assert(
   !tao::pq::result_type< std::optional< invalid > > );

const auto rows = connection->execute(
   "SELECT $1, $2", 42, "Ada" );
const auto owned = rows.pair< const int, std::string >();
const auto borrowed =
   rows.as< std::pair< int, std::string_view > >();
```

The `const int` key is stored by value, as it is in a `std::map`.
The string in `owned` survives replacement or destruction of `rows`. Either operation invalidates the view in `borrowed`.
The same restriction applies to a `const char*` result. For COPY, use borrowed text only while the [current row](Bulk-Transfer.md#reading-rows) is valid.

These rules apply to reading results. You can still pass a pair or tuple of references, including the tuple returned by `std::tie()`, as a query parameter.

## `std::optional< T >`

The built-in optional conversion consumes the same columns as `T`. It returns an empty optional when **all** of those columns are SQL NULL.
Otherwise taoPQ converts the entire group to `T`. A NULL in a required field still throws `conversion_error`.
Only the columns belonging to the optional participate in this check.

For example, a left join can return a user with no matching address.

```c++
using address =
   std::pair< std::string, std::optional< std::string > >;
using entry = std::pair< int, std::optional< address > >;

const auto entries = connection->execute(
   "SELECT u.id, a.street, a.city FROM users u "
   "LEFT JOIN addresses a ON a.user_id = u.id" )
   .vector< entry >();
```

| Street | City | Address |
|---|---|---|
| Main Street | London | Both values present |
| Main Street | NULL | Street present and city empty |
| NULL | London | Throws `conversion_error` |
| NULL | NULL | Empty address optional |

If every field of a matching address can be NULL, the all-NULL case is indistinguishable from a missing address.
Include a non-nullable key in the group when you need to distinguish them.

[`result.optional<T>()`](Result.md#expected-rows-and-columns) checks whether a **row** exists. A single row is converted to `T` even when all its columns are NULL.
Use `result.as< std::optional< T > >()` to require one row and check its **value** for NULL.

### Optional result requirements

`result.optional<T>()` and the built-in conversion to `std::optional<T>` construct the contained value from the converted `T`.
Both require a non-reference result type `T` that can be constructed from `T&&`. An explicit move constructor is sufficient.

`row.optional<T>()`, `row.optional<T>(column)` and `field.optional<T>()` use the registered conversion for `std::optional<T>`.
They require `T` to be a result type and the optional conversion to support the corresponding [query or COPY row](#checking-conversion-support).
`field.optional<T>()` also requires both `T` and `std::optional<T>` to consume exactly one column.
A custom `result_traits<std::optional<T>>` can construct an immovable value in place. This does not enable `result.optional<T>()`.
For a custom [direct conversion](#direct-and-row-conversions), provide `null()` returning an empty `std::optional<T>` if SQL NULL should produce an empty optional.

With C++26 optional reference support (`__cpp_lib_optional >= 202506L`), the row and field helpers also accept `T = U&` or `const U&` if you register conversions for both `T` and `std::optional<T>`.
The referenced object must outlive every use of the reference. Never return a reference to a temporary created during conversion.
Without that library support, the helpers reject lvalue references. They always reject rvalue references.

In generic code, check the intended call in a `requires` expression. The helper rejects unsupported references before instantiating `std::optional<T>`.

```c++
template< typename T >
concept optional_field = requires( const tao::pq::field& f ) {
   f.optional< T >();
};
```

### Composing optional results

The following examples use C++23 `std::optional` operations. Include `<optional>` and `<string>`.
Check for `__cpp_lib_optional >= 202110L` in `<version>` if you support multiple standard libraries.
On older standard libraries, use `if` to test each optional and `value_or()` for a default value.

Use the [tutorial's temporary table](Getting-Started.md#insert-two-rows-together) on the same connection after committing the inserts.
Try the lookup with `name` set to `"Ada"`, `"Grace"` and `"Morgan"`.
The primary key guarantees at most one row. In `optional<std::optional<T>>()`, the outer optional represents the row and the inner optional represents the nullable city.

```c++
using city = std::optional< std::string >;
const std::string name = "Grace";
const auto reader = connection->execute(
   "SELECT city FROM readers WHERE name = $1", name )
   .optional< city >();
```

Use `transform()` to choose a label for an existing reader. The outer `value_or()` supplies the label for a missing reader.

```c++
const auto label = reader
   .transform( []( const city& value ) {
      return value.value_or( "Unknown city" );
   } )
   .value_or( "Unknown reader" );
```

If both kinds of absence mean the same thing to the application, `and_then()` returns the inner optional directly.

```c++
const auto known_city = reader.and_then(
   []( const city& value ) { return value; } );
```

| `name` | Query result | `label` | `known_city` |
|---|---|---|---|
| `"Ada"` | One row with `London` | `"London"` | `"London"` |
| `"Grace"` | One row with SQL NULL | `"Unknown city"` | `std::nullopt` |
| `"Morgan"` | No row | `"Unknown reader"` | `std::nullopt` |

An empty city string is a value. Both `label` and `known_city` would contain `""`.

Use `or_else()` to compute a fallback only when an optional is empty.
For example, if you already have a row with nullable columns `nickname` and `given_name`, read the given name only if the nickname is NULL.

```c++
const auto preferred = row[ "nickname" ]
   .optional< std::string >()
   .or_else( [ & ] {
      return row[ "given_name" ].optional< std::string >();
   } );
```

These operations do not catch exceptions. Row count, column count and conversion errors still propagate.

## `std::pair< T, U >`

`pair<T, U>()` calls `as<std::pair<T, U>>()` on a result, row or COPY row.
Each element can consume multiple columns. For example, `std::pair<int, std::pair<int, int>>` reads three columns.

For each element, taoPQ ignores top-level `const` and `volatile` when selecting the conversion and preserves them in the returned pair or tuple.
For example, `rows.pair< const int, std::string >()` converts the first column as `int` and stores a `const int` key.
Each element must be constructible from its converted value. [Reference elements](#references-in-result-types) are rejected.

## `std::tuple< Ts... >`

`tuple<Ts...>()` calls `as<std::tuple<Ts...>>()` on a result, row or COPY row.
The [same element rules as for pairs](#stdpair-t-u-) apply to tuples, including those produced by [multi-argument iteration](Result.md#typed-iteration).
A one-element tuple preserves its element's conversion mechanism and column count.
For example, `rows.tuple< std::pair< int, int > >()` reads two columns and returns a tuple containing one pair.
An empty tuple is not a result type. Pairs, tuples and optionals must be able to construct their elements from the converted values.

## Aggregates

A [registered aggregate](Aggregate-Support.md#registration) reads its members in declaration order. List the columns in that order in the query.
The [complete example](Aggregate-Support.md#example) uses the same type for inserting and reading users.

## Custom Data Types

Custom data types can be registered in two different ways, by using a `from_taopq()` function or method, or by specializing the `tao::pq::result_traits` class template.
See [Testing result traits](#testing-result-traits) for checks that work with either approach.

### `from_taopq()`

You can use a function or method called `from_taopq()`, which takes one or more suitable parameters and returns a new instance of your type.
There are multiple places where this function or method can be placed.

#### Intrusive Placement

If you have control over a class type, you can add a static method called `from_taopq()`.
The method can be marked `noexcept` if applicable.

```c++
class my_int_wrapper
{
private:
   int value;

public:
   explicit my_int_wrapper( int v ) : value( v ) {}

   static auto from_taopq( const int v ) noexcept
   {
      return my_int_wrapper( v );
   }
};
```

taoPQ converts the columns to the function’s argument types before calling `from_taopq()`.
This preserves [field and array positions](#errors-in-custom-conversions) if a built-in argument conversion fails.
The method must return the registered type and take at least one argument.
Each argument consumes the columns of its result type, including a single argument that itself uses a row conversion.
Converted arguments are temporaries. You can receive them by value, by const reference or by rvalue reference.
A mutable lvalue reference such as `int&` cannot bind to a converted integer.

A single direct argument receives its type's `null()` value for SQL NULL, just like a nullable argument in a multi-column conversion.

```c++
struct score
{
   int value;

   static auto from_taopq( std::optional< int > input )
      -> score
   {
      return { input.value_or( -1 ) };
   }
};

const auto rows = connection->execute(
   "SELECT $1", tao::pq::null );

const auto fallback = rows.as< score >();  // score{ -1 }
const auto absent =
   rows.as< std::optional< score > >();  // std::nullopt
```

With an outer optional, the NULL check precedes the conversion to `score`.
If the argument is a required `int`, SQL NULL still throws `conversion_error`.

#### Non-Intrusive Placement

For a class you cannot modify, define the same static `from_taopq()` member in a `tao::pq::bind<T>` specialization.

```c++
struct some_coordinates
{
   double x, y, z;
};

template<>
struct tao::pq::bind< some_coordinates >
{
   static auto from_taopq(
      const double x,
      const double y,
      const double z ) noexcept
   {
      return some_coordinates{ x, y, z };
   }
};
```

`from_taopq()` must be a static member of the target class or its `bind` specialization.
[Argument-dependent lookup](https://en.cppreference.com/w/cpp/language/adl) considers the input types. The return type alone cannot distinguish two free functions with identical arguments.

### Ownership of custom conversions

Use `tao::pq::result_traits_self_contained<T>` to query whether a result conversion produces [self-contained values](#self-contained-and-borrowed-results).
Applications must not specialize this variable template for any type.

By default, a `from_taopq()` conversion is self-contained if all its converted arguments are self-contained.
To override this inference, declare a public `static constexpr bool` alongside the function.

| Conversion | Optional ownership member |
|---|---|
| `T::from_taopq()` | `T::taopq_self_contained` |
| `tao::pq::bind<T>::from_taopq()` | `tao::pq::bind<T>::self_contained` |

Only the member on the class providing the conversion applies. An override with the wrong type or a nonconstant value makes the conversion unavailable.
Use `true` only if every returned value remains valid after the input storage is released. Use `false` to apply the borrowing rules.
Never retain references to temporary arguments created during conversion, even when you take an argument by reference.

For example, this conversion takes a borrowed view but keeps only its length.

```c++
struct text_length
{
   std::size_t bytes;

   static constexpr bool taopq_self_contained = true;

   static auto from_taopq( std::string_view text ) noexcept
      -> text_length
   {
      return { text.size() };
   }
};

static_assert( tao::pq::self_contained_result_type< text_length > );
```

If you specialize [`result_traits<T>`](#taopqresult_traits-t-) yourself, use its optional `self_contained` member.
The default conversions for optionals, pairs, tuples and registered aggregates derive ownership from their components.

### `tao::pq::result_traits< T >`

<details class="custom-block details">
<summary>Declarations of <code>result_traits</code>, <code>result_traits_size</code> and <code>result_traits_self_contained</code></summary>

```c++
template< typename >
struct result_traits;

template< typename >
inline constexpr std::size_t result_traits_size = 1;

template< typename T >
   requires requires { result_traits< T >::size; }
inline constexpr std::size_t result_traits_size< T >
   = result_traits< T >::size;

template< typename T >
inline constexpr bool result_traits_self_contained = false;

template< typename T >
   requires requires { result_traits< T >::self_contained; }
inline constexpr bool result_traits_self_contained< T >
   = result_traits< T >::self_contained;
```

</details>

For direct control over decoding, specialize `tao::pq::result_traits<T>` for your type.
For a [reserved scalar conversion](Headers.md#reserved-scalar-conversions), specialize the traits for a distinct wrapper type instead.

For a single field, implement `from( const char* )` to convert a non-null, zero-terminated value.
To give SQL NULL a value of type `T`, also provide a static `null()` function. Both functions must return exactly `T`.

Both metadata members are optional.

* `static constexpr std::size_t size` gives the number of columns consumed by the conversion. It must be positive and defaults to one.
* `static constexpr bool self_contained` declares whether the returned value is independent of the input. It defaults to `false` (borrowed).

Use `tao::pq::result_traits_size<T>` only to query the column count. Applications must not specialize it for any type.
For a custom row conversion, declare the width in `result_traits<T>::size`. A separate override can cause an enclosing conversion to read the wrong columns.

The result concepts require the exact member types shown above and constant expressions for their values.
The same checks apply to [ownership overrides for `from_taopq()`](#ownership-of-custom-conversions).
An invalid member rejects both direct and row conversions. Only an omitted member receives its default.
For example, `static constexpr auto size = 2;` deduces `int`. Use `static constexpr std::size_t size = 2;` instead.

If your specialization produces independent values, declare `static constexpr bool self_contained = true;` to use it for direct conversions on temporary query results, SQL array elements or COPY collections.

```c++
struct label
{
   std::string text;
};

template<>
struct tao::pq::result_traits< label >
{
   static constexpr bool self_contained = true;

   static auto from( const char* text ) -> label
   {
      return { text };
   }

   static auto null() -> label
   {
      return { "(unlabelled)" };
   }
};
```

For SQL NULL, `as< label >()` returns the fallback label.
`as< std::optional< label > >()` returns an empty optional without calling `result_traits< label >::null()`.
If you omit `null()`, reading SQL NULL as `label` throws `conversion_error`.

### Direct and row conversions

The variable templates `tao::pq::result_traits_size<T>` and `tao::pq::result_traits_self_contained<T>` report the conversion's column count and ownership.
Applications must not specialize either query. The result concepts do not validate such specializations.
In generic code, check `tao::pq::result_type<T>` before reading `result_traits_size<T>` or `result_traits_self_contained<T>` directly.
Reading these variables for malformed traits can cause a compilation error.

For pairs, tuples, registered aggregates and both forms of `from_taopq()`, taoPQ adds the column counts of the components at compile time.
The total must fit in `std::size_t`. If it overflows, `tao::pq::result_type<T>` is false and the conversion is unavailable for both query results and COPY rows.
The built-in optional conversion consumes the same number of columns as its contained type.

* `result_type_direct<T>` requires a one-column conversion from a `const char*` lvalue. If `result_traits<T>::null()` is callable, it must return exactly `T`.
* `result_type_composite<T>` accepts a conversion from a row slice of one or more columns when there is no direct conversion.
* `result_type<T>` accepts either form for ordinary query results. Fields accept either form when the width is one. SQL array elements require a self-contained direct conversion.

The direct `from()` takes precedence when both forms are available.
A mismatched `null()` return type rejects the conversion at compile time, even for non-null input. There is no fallback to the row overload.
Row-only conversions handle SQL NULL in `from()` and ignore `null()`.

For direct conversions, taoPQ checks and calls `from()` with a local `const char*` variable.
This applies to query and COPY fields, SQL array elements and conversions through wrappers such as `std::optional<T>`.
An overload that accepts only `const char*&&` does not provide a direct conversion.

If `from()` takes `const char*&`, reassigning the pointer affects only the local variable. Do not retain a reference to that variable.
For fields, a copy of the pointer still borrows the text from the [query result](Result.md#temporary-results-and-borrowing) or [current COPY row](Bulk-Transfer.md#reading-rows).
Custom row and field conversions may inspect other columns but must leave the [COPY reader](Bulk-Transfer.md#reader-callbacks) alive and unchanged, including for [nonblocking COPY](Nonblocking-COPY.md#copy-ownership-and-recovery).
SQL array elements use temporary text storage and must produce [self-contained values](#self-contained-and-borrowed-results).

For a row conversion, implement `from( const tao::pq::row& )` and add `from( const tao::pq::table_row& )` for COPY.
Alternatively, constrain a shared template to the two row types. An unconstrained template can accidentally accept `const char*` during direct conversion detection.

```c++
struct user_id
{
   int value;
};

template<>
struct tao::pq::result_traits< user_id >
{
   static constexpr bool self_contained = true;

   template< typename Row >
      requires( std::same_as< Row, tao::pq::row >
         || std::same_as< Row, tao::pq::table_row > )
   static auto from( const Row& input ) -> user_id
   {
      return { input.template as< int >() };
   }
};
```

taoPQ checks and calls `from()` with the row slice as a const lvalue, even when the caller uses a temporary row.
The slice contains exactly `result_traits_size<T>` columns, numbered from zero.

The example copies the integer. Do not retain a reference to the slice object after `from()` returns.
A copy of the slice or a view into a field still borrows the [query result](Result.md#temporary-results-and-borrowing) or [current COPY row](Bulk-Transfer.md#reading-rows).

### Checking conversion support

<details class="custom-block details">
<summary>Direct, composite and self-contained result concepts</summary>

```c++
template< typename T >
concept result_type_direct = internal::valid_result_metadata< T >
                             && internal::has_direct_from< T >
                             && internal::valid_result_null< T >;

template< typename T >
concept result_type_composite
   = internal::valid_result_metadata< T >
     && ( result_traits_size< T > > 0 )
     && !internal::has_direct_from< T >
     && requires( const row& r ) {
           { result_traits< T >::from( r ) } -> std::same_as< T >;
        };

template< typename T >
concept result_type
   = result_type_direct< T > || result_type_composite< T >;

template< typename T >
concept self_contained_result_type
   = result_type< T > && result_traits_self_contained< T >;
```

</details>

Direct conversions work with both ordinary results and COPY. A conversion that uses query metadata such as `row.name( 0 )` can accept only `const tao::pq::row&`.
It still satisfies `tao::pq::result_type<T>`. COPY requires the conversion to also accept `const tao::pq::table_row&`.
Providing only a COPY overload does not register a result type.

Check the operation you intend to use in a `requires` expression.

```c++
template< typename T >
concept readable_from_copy =
   requires( const tao::pq::table_row& r ) {
      r.as< T >();
   };

static_assert(
   readable_from_copy< std::optional< user_id > > );
static_assert( readable_from_copy< std::string_view > );
```

The check includes the components of optionals, pairs, tuples, registered aggregates and arguments of both forms of `from_taopq()`.
For example, wrapping a query-only conversion in `std::optional` still limits it to ordinary results.
[`table_reader::iter<T>()`](Bulk-Transfer.md#typed-copy-iteration) accepts the same conversions as `table_row::as<T>()`, including values that borrow the current row.
[Collecting COPY rows](Bulk-Transfer.md#reading-rows) additionally requires self-contained values.

Constraints check declarations and the expressions used by taoPQ. They cannot verify arbitrary function bodies.
If a custom conversion needs operations available only on ordinary rows, restrict its signature accordingly.

### Testing result traits

Include `<tao/pq.hpp>` and your conversion header in your tests.
The examples throw `std::runtime_error` (from `<stdexcept>`) on failure. You can use your test framework's assertions instead.

Check both the conversion itself and the types you build from it.
For example, [`label`](#taopqresult_traits-t-) and [`user_id`](#direct-and-row-conversions) each consume one column.
Only `label` has the direct conversion required for a SQL array element.
Use the `readable_from_copy` concept defined [above](#checking-conversion-support) to check COPY support for the pair.

```c++
using named_user =
   std::pair< user_id, std::optional< label > >;

static_assert( tao::pq::result_type_direct< label > );
static_assert( tao::pq::result_type_composite< user_id > );
static_assert(
   tao::pq::result_type< std::vector< label > > );
static_assert(
   !tao::pq::result_type< std::vector< user_id > > );

static_assert(
   tao::pq::result_traits_size< named_user > == 2 );
static_assert(
   tao::pq::self_contained_result_type< named_user > );
static_assert( readable_from_copy< named_user > );
```

Test a direct conversion without a database. Pass a pointer variable to `from()`, just as taoPQ does.
`self_contained_result_type` checks the declared ownership. Change the input in place to check that `label` actually copied the text.

```c++
std::string source = "Ada";
const char* value = source.c_str();
const auto decoded =
   tao::pq::result_traits< label >::from( value );

source.front() = 'E';
if( decoded.text != "Ada" ) {
   throw std::runtime_error( "label borrowed its input" );
}
```

For a [borrowed result](#self-contained-and-borrowed-results), keep the input alive and unchanged while checking the returned value.

With an open [connection](Getting-Started.md), read the same SQL NULL through the optional and directly as a `label`.
This also exercises the row conversion for `user_id` inside a pair.

```c++
const auto rows = connection->execute(
   "SELECT $1, $2", 42, tao::pq::null );
const auto [ id, nickname ] = rows.as< named_user >();
const auto fallback = rows[ 0 ][ 1 ].as< label >();

if( id.value != 42 || nickname
    || fallback.text != "(unlabelled)" ) {
   throw std::runtime_error( "unexpected user conversion" );
}
```

Also test malformed input. Replace `42` with `"bad"` in the call to `execute()`. Reading the row as `named_user` throws [`tao::pq::conversion_error`](#conversion-errors) because `"bad"` cannot be read as an integer.
For an [optional spanning several columns](#stdoptional-t-), test both an entirely NULL group and a partially NULL group.
If you support COPY, run the same cases through [`table_reader`](Bulk-Transfer.md#reading-rows) to exercise the `table_row` overload.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
