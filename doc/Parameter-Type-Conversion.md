# Parameter Type Conversion

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Pass parameter values to `execute()` after the SQL statement or prepared identifier.

With an [open connection](Connection.md#creating-a-connection), this passes text and an integer separately. PostgreSQL returns `Ada is 42`.

```c++
const std::string name = "Ada";
const auto result = connection->execute(
   "SELECT $1 || ' is ' || $2", name, 42 );
const auto label = result.as< std::string >();
```

[Built-in types](#built-in-types) · [Arrays](#array-parameter-types) · [Custom types](#custom-data-types) · [Borrowed data](#return-values-and-lifetimes)

Each fixed-width argument supplies 1 to 65,535 [positional parameters](Statement.md#positional-parameters), counting all columns of nested pairs, tuples and registered aggregates.
A [PostgreSQL array](#array-parameter-types) occupies one position regardless of its length. To give each element separate positions, use [`bind_range()`](Statement.md#binding-a-range).
For generic code, [check parameter support](#checking-parameter-support) for the argument types you pass.

<a name="fundamental-types"></a>

## Built-in types

### Scalars and nullable values

| Value to bind | C++ argument |
|---|---|
| Boolean | `bool` |
| One non-NUL ASCII character | `char` |
| Integer | `signed char`, `unsigned char`, and the signed and unsigned forms of `short`, `int`, `long` and `long long` |
| [Floating-point number](#floating-point-parameters) | `float`, `double`, `long double` |
| [Text](#string-parameters) | `std::string`, `std::string_view`, `char*`, `const char*`, bounded character arrays including string literals |
| [SQL NULL](#null) | `tao::pq::null` or a disengaged [`std::optional<T>`](#stdoptional-t-) |
| [Object identifier](#object-identifier-parameters) | `tao::pq::oid` |
| [Date, time or interval](Chrono.md) | Supported `std::chrono` types |

A plain `char` represents one character in a single UTF-8 byte. Values outside `0x01` through `0x7f` throw `std::invalid_argument` before sending data.
For a multibyte character, pass its complete UTF-8 representation as a string or string view. Use `signed char` or `unsigned char` for integers.

If you construct `parameter_traits<T>` directly for a signed or unsigned integer type, the argument must have type `T` after removing cv-qualifiers and references.
Ordinary binding selects the matching specialization automatically.

### Buffers, arrays and multiple positions

| Value to bind | C++ argument |
|---|---|
| [Binary data](Binary-Data.md#binary-parameters) | `std::vector<std::byte>` with any allocator, `std::span<std::byte>` or `std::span<const std::byte>` of any extent |
| [Binary wire format](Binary-Data.md#binary-wire-format) | `tao::pq::binary_parameter` for a single `bytea` SQL parameter |
| [Array](#array-parameter-types) | `std::array`, `std::list`, `std::set`, `std::span`, `std::unordered_set`, `std::vector` or [`as_array(range)`](#explicit-array-conversion). Byte vectors and byte spans bind as `bytea`. |
| Multiple positions | [`std::pair`](#stdpair-t-u-), a [nonempty tuple](#stdtuple-ts-), a [registered aggregate](#aggregates) or a [dynamic list](Statement.md#dynamic-parameters) |

## NULL

```c++
struct null_t final
{
   explicit constexpr null_t( int ) {}
};

inline constexpr null_t null{ 0 };
```

Use `tao::pq::null` or a disengaged `std::optional< T >` to pass SQL `NULL`.
An engaged optional passes its contained value, even when that value is empty.

* Empty strings and string views bind as empty text.
* Empty byte vectors and byte spans bind as zero-length `BYTEA` values.
* A null `char*` or `const char*` binds as SQL `NULL`, `""` as empty text and `"NULL"` as the four characters `NULL`.
* An empty array binds as an array with no elements. An array containing a single SQL `NULL` has one element.

These distinctions also apply to prepared statements, dynamic parameters, array elements and `COPY` via `table_writer::insert()`.

To match a nullable column, decide what an empty optional means. With `WHERE city = $1`, a NULL parameter matches no rows.
Use `IS NOT DISTINCT FROM` to match equal values or two NULLs. This query finds Grace in the [tutorial's table](Getting-Started.md#read-the-rows).

```c++
const std::optional< std::string > city;
const auto names = connection->execute(
   "SELECT name FROM readers "
   "WHERE city IS NOT DISTINCT FROM $1",
   city )
   .vector< std::string >();
```

If an empty optional should include **all** cities, [omit the filter](Statement.md#binding-and-generating-placeholders).

To send arrays with SQL NULL elements, keep PostgreSQL's [`array_nulls`➚](https://www.postgresql.org/docs/current/runtime-config-compatible.html#GUC-ARRAY-NULLS) set to `on` (the default).
With `array_nulls` set to `off`, PostgreSQL treats the unquoted `NULL` marker as element text.
For example, a `text[]` receives the string `"NULL"`, while an `integer[]` rejects the input.
This setting does not affect a SQL NULL sent for the entire array.

## Object identifier parameters

Pass a `tao::pq::oid` to bind a single PostgreSQL `oid` parameter. The specialization in `<tao/pq/parameter_traits.hpp>` stores its own unsigned decimal text.
For statements with parameter type information supplied by taoPQ, the type is always `oid::oid` (26), regardless of the identifier's value.
For prepared statements, PostgreSQL determines parameter types at preparation time.

```c++
const auto name = connection->execute(
   "SELECT typname FROM pg_catalog.pg_type WHERE oid = $1",
   tao::pq::oid::int4 ).as< std::string >();  // "int4"
```

* `tao::pq::oid::invalid` sends the numeric value zero.
* An empty `std::optional<tao::pq::oid>` sends a typed SQL NULL. Plain `tao::pq::null` leaves the type to PostgreSQL.
* The libpq typedef `Oid` retains ordinary unsigned integer parameter behavior, including type inference.
* A `std::vector<tao::pq::oid>` binds as `oid[]`. See [array parameter types](#array-parameter-types).

The same decimal representation works for text COPY. See also [reading object identifiers](Result-Type-Conversion.md#object-identifier-results).

## Floating-point parameters

taoPQ formats finite `float`, `double` and `long double` values as text using the type's `max_digits10` precision.
Formatting uses a decimal point and no digit grouping, regardless of the application's locale.
The precision guarantee assumes the default rounding mode (round to nearest). taoPQ leaves the rounding mode unchanged.
This applies to individual parameters, dynamic bindings, arrays and typed COPY.
For example, `std::vector<double>{ 1.5, 2.5 }` produces `{1.5,2.5}` even in a decimal-comma locale.
It preserves the sign of zero and writes infinities and NaNs as `INF`, `-INF` and `NAN`.
The PostgreSQL destination type can impose its own precision and range limits.

Floating-point parameter traits own the formatted text. Their constructors can throw.
If formatting fails or the text cannot fit in the buffer, taoPQ throws `tao::pq::error` before sending the parameter or COPY row.
[Reading floating-point results](Result-Type-Conversion.md#floating-point-results) also uses a decimal point regardless of locale.

## String parameters

taoPQ sends character arrays, `char*`, `const char*`, `std::string` and `std::string_view` in text format with the parameter type left unspecified.
PostgreSQL infers the type from the SQL context. For a prepared statement, PostgreSQL reads the text using the type established at preparation time.
The same rules apply to dynamic parameters and pipelines.

```cpp
const auto id = conn->prepare(
   "parse_integer", "SELECT $1::integer" );

const auto n = conn->execute( id, std::string( "1234" ) )
   .as< int >();  // 1234

const auto m = conn->execute(
   "SELECT $1 + 1", std::string_view( "41" ) )
   .as< int >();  // 42
```

The parameter traits borrow character arrays, C strings and `std::string` objects. Keep them alive and unchanged through the call, including during callbacks.
The traits copy a `std::string_view` into a zero-terminated string, so a substring needs no trailing zero. This copy can allocate.

Without a [dynamic parameter list](Statement.md#dynamic-parameters), `execute()` and `send()` borrow even `std::string` rvalues.
Passing a dynamic list, even an empty one, selects dynamic binding for all parameters.
Dynamic lists capture values at binding time and keep their own storage.
They copy `std::string` lvalues and can move from non-const `std::string` rvalues passed as top-level arguments.
The move can happen before validation, even if the call later throws.
To preserve a string's contents, pass it as an lvalue.

If you construct `parameter_traits<std::string>` or `parameter_traits<std::string_view>` directly, pass the matching type.
Both accept const and non-const lvalues and rvalues. Neither accepts implicit conversions.
If you retain `parameter_traits<std::string>`, keep the source string alive and unchanged while the traits or their copies borrow it.
A temporary string passed directly to `execute()` or `bind()` is safe.

### Explicit text lengths

With [`TAOPQ_USE_EXPLICIT_TEXT_LENGTHS`](Installation.md#explicit-text-lengths) enabled, `execute()` and `send()` pass the byte count of each top-level built-in text value to libpq, avoiding a scan for the terminator.

- For `std::string`, `std::string_view`, character pointers and bounded character arrays, taoPQ reuses the validated byte count. It borrows a string view without copying it. Keep the underlying bytes alive and unchanged through the call, including callbacks.
- For `bool`, `char`, integers, floating-point values and `oid`, taoPQ uses the length of the formatted value.
- For chrono values, [hexadecimal bytea](Binary-Data.md#binary-parameters), direct arrays and [`as_array()`](#explicit-array-conversion), taoPQ uses the size of the complete encoded text. The option leaves the encoding work unchanged.

[Zero-byte checks](#zero-bytes-in-text), size limits, SQL NULL handling and PostgreSQL type inference stay the same.

Passing any dynamic parameter list disables this optimization for the whole call.
Optional, tuple and aggregate members, conversion results and custom traits still use their ordinary binding rules.
The `null` sentinel and [`binary_parameter`](Binary-Data.md#binary-wire-format) keep their original formats.
The option leaves public `parameter_traits`, SQL text and COPY field serialization unchanged.

taoPQ passes format `0x10000` to libpq and [logging callbacks](Logging.md#logging-query-parameters).
This relies on libpq using the supplied length for a nonzero format while sending only the low 16 bits to PostgreSQL, which sees text format zero.
**This behavior is undocumented.** taoPQ does not probe for support at runtime.
A different libpq implementation could reject the format or scan for a terminator, reading past a view and potentially sending unrelated data.

## Parameter lengths

libpq takes an `int` byte count for binary-format parameters.
Constructing the traits for [`binary_parameter`](Binary-Data.md#binary-wire-format) throws `std::length_error` if the raw byte count exceeds `INT_MAX`.

taoPQ checks the byte count of character arrays, C strings, `std::string` and `std::string_view` before passing text to libpq.
For character arrays and C strings, the count excludes the terminating NUL and any unused buffer capacity.
If the count exceeds `INT_MAX`, taoPQ throws `std::length_error` before sending the statement.
PostgreSQL may impose smaller limits on individual values or the complete message.

[Byte vectors and spans](Binary-Data.md#binary-parameters) use hexadecimal text. The encoded length is `2 + 2 * size`.
Inputs larger than `( INT_MAX - 2 ) / 2` bytes throw `std::length_error` before encoding or allocating the hexadecimal buffer.
The same per-value checks apply to array elements and typed COPY fields.

For [direct array parameters](#array-parameter-types) and [`as_array()`](#explicit-array-conversion), the `INT_MAX` byte limit also applies to the complete array text, including braces, delimiters, quotes and escapes.
If the encoded array exceeds this limit, conversion throws `std::length_error`.

Dynamic parameter lists check lengths at binding time. For arrays encoded with `as_array()`, the check happens inside `as_array()` before binding.
If a check fails, `parameter::bind()` and `parameter::reset()` leave the existing bindings unchanged.

## Zero bytes in text

taoPQ throws `std::invalid_argument` for a `char` equal to `'\0'` or a `std::string` or `std::string_view` containing a zero byte anywhere within its size.
This includes a zero byte at the end of the supplied range. The terminating zero outside a string's size is fine.
The check also applies to values inside optionals, tuples and arrays.

Validation happens before sending the statement or the row passed to `table_writer::insert()`.
If validation fails during `parameter::bind()`, `parameter::bind_range()` or `parameter::reset()`, the existing parameters remain unchanged.

Character arrays follow the same [bounded checks as SQL text](Statement.md#text-arguments). A missing terminator throws `std::invalid_argument` before taoPQ reads past the array.

| Parameter | Interpretation |
|---|---|
| String literal or `const char[N]` | Exactly one NUL, at the end. Embedded NULs and zero-padded constant arrays are invalid. |
| Mutable `char[N]` | The first NUL ends the text. Unused capacity after it is ignored. |
| `char*` or `const char*` | A null pointer binds SQL NULL. Otherwise the caller must supply a valid NUL-terminated string. |

These rules apply to the buffer as accessed through the parameter, including through nested optionals, pairs, tuples and [registered aggregates](Aggregate-Support.md).
Passing a composite as const makes its ordinary value members const. A `char (&)[N]` member still refers to a mutable buffer even through a const wrapper.
The same rules apply to SQL, dynamic binding, [array elements](#array-parameter-types) and typed COPY rows.

```c++
using names = std::array< char[ 8 ], 1 >;
std::optional< names > value( names{ "Ada" } );

// Both calls use the array with one element, "Ada".
// Either throws std::invalid_argument if passed
// std::as_const( value ) instead.
connection->execute( "SELECT $1::text[]", value );
tao::pq::parameter<> params( value );
```

Passing an array through a pointer loses its bound. Use forwarding references in your own wrappers to preserve the bound and mutability.
A `const T&` wrapper makes a mutable buffer appear constant. A tuple made with `std::tie` preserves array references, while `std::make_tuple` converts arrays to pointers.
Arrays of unknown bound, volatile character storage and a literal `nullptr` are rejected at compile time.

For a buffer without a terminator or a padded constant array, pass a `std::string_view` covering just the intended text.
For arbitrary bytes, use [binary data](Binary-Data.md).

```cpp
const std::string input( "a\0b", 3 );
conn->execute( "SELECT $1", input.c_str() );  // Sends "a".
conn->execute(
   "SELECT $1",
   tao::pq::to_binary_view( input ) );  // All 3 bytes.

// Throws std::invalid_argument.
conn->execute( "SELECT $1", input );
```

## Array parameter types

For arrays with SQL NULL elements, check the [`array_nulls` requirement](#null).

Array parameters use the same traits for scalar elements as for individual values. For example, `std::array<const int, 2>` and `std::span<const int, 2>` both use the traits for `int`.
If a container represents one scalar, [disable its array classification](#using-a-container-as-a-scalar) before registering the conversion.
Each scalar element must supply exactly one column and support [array serialization](#array-and-copy-serialization).
Check the complete container type with `tao::pq::parameter_type<std::vector<T>>` when binding a vector of elements of type `T`.

When a registered array container yields proxy values, taoPQ converts each proxy to the container's `value_type` before serialization.
For example, a container of `std::tuple<int>` can yield `std::tuple<const int&>` by value.
[`as_array()`](#explicit-array-conversion) uses the proxy's own traits when they support array serialization.

A built-in `char[N]` element represents one text value. The [bounded text checks](#zero-bytes-in-text) apply to each buffer, including during dynamic binding.
For example, a mutable `std::array<char[8], 2>` can hold two shorter strings. Passing the container as const makes both buffers const, so each must have its only NUL in the last position.

For ordinary SQL, taoPQ supplies the array OID when the scalar element's `parameter_traits<T>::type<0>()` is a static constant expression
and [`builtin_array_type()`](Result.md#built-in-array-and-element-types) knows its array type.
This applies to direct, dynamic and nonblocking bindings, including custom traits.

```c++
using tao::pq::oid;
const std::vector< oid > ids{ oid::int4, oid::text };

const auto rows = connection->execute( "SELECT $1", ids );
assert( rows.type( 0 ) == oid::oid_array );
```

Arrays of byte vectors or byte spans bind as `bytea[]`. The `binary_parameter` wrapper cannot serve as an array element.
[Chrono](Chrono.md) arrays use the corresponding date, time, timestamp or interval array type.
A singleton tuple preserves its element's type. For example, `std::vector<std::tuple<oid>>` binds as `oid[]` just like `std::vector<oid>`.
Nested containers use the same OID for every dimension. The type comes from the scalar traits even for an empty array, an array of nulls or a disengaged `std::optional<std::vector<oid>>`.
The last case sends a typed SQL NULL.

If the scalar OID is unspecified, unmapped or requires a runtime call or an instance, PostgreSQL infers the type from the SQL.
For example, use `SELECT $1::int4[]` for a `std::vector<int>` or `SELECT $1::text[]` for a `std::vector<std::string>` when the SQL supplies no other context.
Arrays of booleans and floating-point values also follow server inference.

The array OID can affect which overloads and implicit conversions PostgreSQL selects.
Use an explicit SQL cast when you need a different compatible type.
Prepared statements use the parameter types established at preparation time. COPY uses the target column types.

The array traits read the container during conversion and own the resulting text. Type selection is compile-time only, requires no catalog query and cannot throw.
Element conversion and allocation can still throw during serialization.

### Using a container as a scalar

<details class="custom-block details">
<summary>Array detection for parameters and results</summary>

```c++
template< typename T >
inline constexpr bool is_array = internal::is_array< T >;
template< typename T >
inline constexpr bool is_array_parameter
   = internal::is_array_parameter< T >;
template< typename T >
inline constexpr bool is_array_result
   = internal::is_array_result< T >;
```

</details>

When taoPQ encounters a container inside an array, it uses the following variable templates from `<tao/pq/is_array.hpp>` to decide whether to descend into another dimension.
The scalar element type determines the [delimiter](#array-delimiters) and the parameter array OID.

| Variable template | Default |
|---|---|
| `tao::pq::is_array<T>` | `true` for `std::list`, `std::set`, `std::unordered_set` and `std::vector`, except vectors of `std::byte`. Otherwise `false`. |
| `tao::pq::is_array_parameter<T>` | `is_array<T>`, except that `std::array` and `std::span` default to `true`. Spans of `std::byte` or `const std::byte` default to `false`. |
| `tao::pq::is_array_result<T>` | `is_array<T>`. See [array result containers](Result-Type-Conversion.md#array-result-containers). |

To use a recognized container as a scalar in both directions, specialize `tao::pq::is_array<T>` as `false` when both directions use that default.
To change only one direction or override a parameter-specific default, specialize `tao::pq::is_array_parameter<T>` or `tao::pq::is_array_result<T>` directly.
For example, to bind `std::array<std::byte, 16>` as a scalar UUID, set `is_array_parameter<T>` to `false` and supply the UUID conversion.

A specialization of `parameter_traits<T>` or `result_traits<T>` alone can work for individual values while nested arrays bypass it.
With [`bind<T>`](#binding-a-third-party-type), the array and scalar conversions can also be ambiguous.
Put the classification and conversion specializations in the same header. Include it before the first use of the type with taoPQ in every translation unit.

For example, suppose an application uses `std::vector<unsigned char>` for one PostgreSQL [`bytea`](Binary-Data.md#binary-parameters) value.
Because `byte_buffer` is an alias, the specializations apply to every `std::vector<unsigned char>` in the program.
If you also need its default array conversion, use a distinct wrapper type for the scalar.

```c++
#include <algorithm>
#include <cstddef>
#include <vector>
#include <tao/pq.hpp>

using byte_buffer = std::vector< unsigned char >;

template<>
inline constexpr bool
   tao::pq::is_array< byte_buffer > = false;

template<>
struct tao::pq::bind< byte_buffer >
{
   [[nodiscard]] static auto to_taopq(
      const byte_buffer& value )
      -> tao::pq::binary_view
   {
      return tao::pq::to_binary_view( value );
   }

   [[nodiscard]] static auto from_taopq(
      const tao::pq::binary& value )
      -> byte_buffer
   {
      byte_buffer result( value.size() );
      std::ranges::transform(
         value, result.begin(),
         []( const std::byte b ) {
            return std::to_integer< unsigned char >( b );
         } );
      return result;
   }
};
```

Each buffer occupies one array element, even when the buffers have different lengths. The following example assumes an open `connection`.

```c++
const byte_buffer data{ 0, 255 };
using batch = std::vector< byte_buffer >;
const batch values{ data, {} };

const auto rows = connection->execute(
   "SELECT $1, $2", data, values );
const auto one = rows[ 0 ].get< byte_buffer >( 0 );  // bytea
const auto many = rows[ 0 ].get< batch >( 1 );      // bytea[]
```

[`tao::pq::as_array(values)`](#explicit-array-conversion) also produces a `bytea[]`.
Calling `tao::pq::as_array(data)` explicitly iterates the buffer itself. With `SELECT $1::int[]`, the result is `{0,255}`.

### Explicit array conversion

```c++
template< internal::array_range R >
[[nodiscard]] auto as_array( R&& range );
```

Use `tao::pq::as_array()` to send a finite input range as **one PostgreSQL array**.
For a supported container such as `std::vector<int>`, pass it directly unless you want to capture its contents now and reuse the encoding.
Use [`parameter::bind_range()`](Statement.md#binding-a-range) when each element should supply separate SQL parameters.

```c++
auto even = std::views::iota( 1, 6 )
   | std::views::filter( []( int n ) { return n % 2 == 0; } );

const auto ids = tao::pq::as_array( even );

const auto rows = connection->execute(
   "SELECT $1::int[]", ids );
const auto values = rows.as< std::vector< int > >();  // 2, 4
```

Declared in `<tao/pq/parameter_traits_array.hpp>` and included by `<tao/pq.hpp>`.

`as_array(range)` takes an input range by forwarding reference (`R&&`). Its elements must be array-serializable. Keep its `[[nodiscard]]` return value for binding.

The function traverses the range once in iteration order and encodes each element before advancing.
Keep the range valid during traversal and any borrowed element data valid until that element is encoded.
Temporary ranges and [views into the current COPY row](Bulk-Transfer.md#typed-copy-iteration) are safe under these rules.
For example, [`tao::pq::as_array( reader.iter< std::string_view >() )`](Bulk-Transfer.md#range-adaptors-and-copy-consumption) captures a single text column before each borrowed view expires.
The function stores the complete array text without collecting the elements in an intermediate container.

The return type is unspecified. Use `auto` to store the copyable, movable result.
It owns the encoded text, retains no references to the input and preserves the [array OID](#array-parameter-types) or `tao::pq::oid::invalid` for server inference.
Use it in statements and typed COPY inserts. Its traits borrow the text during conversion. A dynamic parameter list copies the encoded text when binding.
After moving from an array parameter, assign a new value before using it again.

Do not specialize `parameter_traits` for the return type. Direct execution can bypass a replacement and send the text that `as_array()` already encoded.
To change how individual elements are encoded, [customize the element type](#custom-data-types).

An empty range produces an empty array. A disengaged optional element produces a NULL element.
To send SQL NULL for the whole array, use a disengaged optional. With the view above, `decltype` deduces the type without traversing the range.

```c++
using encoded = decltype( tao::pq::as_array( even ) );
const std::optional< encoded > missing;
```

* Each element must support single-column [array serialization](#array-and-copy-serialization). It need not support COPY individually.
  taoPQ uses the dereferenced element directly when possible. For a proxy value such as `std::vector<bool>::reference`, it can use an implicit conversion to the range's value type.
* Only the outer range needs explicit conversion. For additional dimensions, use supported array containers as elements.
  Arbitrary nested views and values returned by `as_array()` do not automatically become array elements.
* A range of `char[N]` buffers produces one text element per buffer. Passing a string itself processes individual characters.
  A string literal includes its terminating NUL, so `as_array( "abc" )` throws `std::invalid_argument`.
  A range of `std::byte` has no scalar element conversion. Pass a byte vector directly for `bytea` or a range of binary values for `bytea[]`.

**Consumption and failure.** In `params.bind( tao::pq::as_array( range ) )`, conversion runs before `bind()` checks capacity.
Range operations can block or have side effects. Iteration, conversion and allocation exceptions propagate.
If the encoded array exceeds the [parameter length limit](#parameter-lengths), conversion throws `std::length_error`.
No partial value is returned. Input consumption and other side effects are not undone.

## Array delimiters

<details class="custom-block details">
<summary>Default <code>array_delimiter</code> and forwarding specializations</summary>

```c++
template< typename T >
inline constexpr char array_delimiter = ',';
template< typename T >
inline constexpr char array_delimiter< std::optional< T > >
   = array_delimiter< std::decay_t< T > >;
template< typename T >
inline constexpr char array_delimiter< std::tuple< T > >
   = array_delimiter< std::decay_t< T > >;
```

</details>

taoPQ uses `tao::pq::array_delimiter<T>` for the scalar element type `T` when writing and reading arrays, including COPY transfers.
The default is a comma. PostgreSQL uses a semicolon for `box` because its coordinates contain commas.
For other types, check the element type's [`pg_type.typdelim`](https://www.postgresql.org/docs/current/catalog-pg-type.html).

Use a dedicated C++ type for elements that need a different delimiter.
For example, this wrapper stores the text representation of a PostgreSQL `box` and delegates quoting to taoPQ's string conversion.

```c++
struct box_text
{
   std::string text;

   auto to_taopq() const noexcept -> std::string_view
   {
      return text;
   }

   static auto from_taopq( std::string value ) -> box_text
   {
      return { std::move( value ) };
   }
};

template<>
inline constexpr char
   tao::pq::array_delimiter< box_text > = ';';
```

Declare the specialization alongside the scalar type, before its first array conversion.
The same delimiter applies at every dimension.
Both `std::optional<T>` and `std::tuple<T>` use the delimiter of `std::decay_t<T>`.
For example, the specialization for `box_text` also applies to `std::tuple<box_text&>` and, with C++26 library support, `std::optional<const box_text&>` parameters.

The delimiter must be ASCII so it cannot split a multibyte UTF-8 character.
Both parameter and result conversions reject non-ASCII bytes, the zero byte, braces, double quote, backslash and the uppercase letters `N`, `U` and `L` at compile time.
The last three can split the unquoted SQL NULL marker. For example, with `U` as the delimiter, `{NULL}` could also represent the two strings `N` and `LL`.

```c++
const std::vector< box_text > boxes{
   { "(1,1),(0,0)" },
   { "(3,3),(2,2)" }
};

const auto result = connection->execute(
   "SELECT $1::box[]", boxes );
const auto values = result.as< std::vector< box_text > >();
```

If you implement `parameter_traits<T>::element()` yourself, quote and escape element text that contains the delimiter or other array syntax.

## `std::optional< T >`

An engaged optional supplies the columns of `T`. An empty optional supplies one SQL NULL per column.
For example, an empty `std::optional< std::pair< int, int > >` binds two NULLs and [generates two placeholders](Statement.md#binding-and-generating-placeholders).
An empty optional retains [static metadata for each column](#composite-parameter-metadata). When an accessor requires an instance, the corresponding default is `oid::invalid` for the type or `0` (text) for the format.
An empty optional always supplies a null value pointer and a length of zero.

When the optional owns its value, taoPQ normally passes the value to its parameter traits as `const T&`, even for a mutable lvalue.
For fixed-width statements and typed COPY inserts, taoPQ forwards the value of a non-const rvalue optional as `T&&` if the traits can be constructed that way.
Otherwise, taoPQ falls back to `const T&`.
[Dynamic binding](#argument-access-during-dynamic-binding) uses lvalue access even for temporaries.
For mutable optionals, taoPQ preserves mutable access to character buffers for the [bounded text checks](#zero-bytes-in-text).

With C++26 library support (`__cpp_lib_optional >= 202506L`), an engaged `std::optional<T&>` borrows the referenced object.
Keep that object alive and unchanged during conversion.
taoPQ passes it to the parameter traits as `T&` even when the optional is const or passed with `std::move`.
Use `std::optional<const T&>` for const access.

If you construct `parameter_traits<std::optional<T>>` directly, pass a matching `std::optional<T>` or `std::nullopt`.
Construction from `std::nullopt` is `noexcept` and skips construction of the inner traits.
If the traits borrow the contained value, keep it alive and unchanged while the traits or their copies use it.

## `std::pair< T, U >`

A pair supplies the columns of `T` followed by the columns of `U`.
Each element can supply multiple columns. For example, `std::pair<std::pair<int, int>, int>` supplies three parameters.
Pairs and tuples share the same [element access rules](#pair-and-tuple-element-access).

## `std::tuple< Ts... >`

A nonempty tuple supplies its elements' columns in tuple order for both SQL parameters and COPY fields.
A one-element tuple generates exactly the parameters of its element, even when that element spans multiple columns.
Tuples of references such as `std::tie( id, name )` borrow the referenced objects. Keep them alive and unchanged during conversion.

The order in which taoPQ calls the elements' conversion functions is unspecified.
If the order matters, convert the elements in separate statements before forming the tuple.

## Pair and tuple element access

For fixed-width statements and typed COPY inserts, taoPQ selects one forwarding rule for the entire pair or tuple.

* For a non-const rvalue, taoPQ forwards each element as in `std::get<I>(std::move(value))` if every element can construct its traits this way.
* Otherwise, taoPQ reads ordinary value elements as const lvalues. [Dynamic binding](#argument-access-during-dynamic-binding) always uses this rule, even for temporaries.

For example, consider a `std::pair<T, U>` with two value elements. Suppose the traits for `T` accept `const T&` and delete the `T&&` overload.
Even with `std::move(pair)`, taoPQ passes the second element as `const U&`. If its traits require `U&&`, the call fails to compile.

Elements of type `T&` and `const T&` keep their declared reference types.
A `T&&` element supplies `T&&` when taoPQ forwards the elements of an rvalue and `T&` otherwise.
Mutable character buffers retain their [bounded text rules](#zero-bytes-in-text).

If you construct pair or tuple parameter traits directly, pass the matching pair or tuple type, including the element reference types.
For example, `std::tie(name)` for a mutable `std::string` supplies a `std::tuple<std::string&>`.
Keep any borrowed elements alive and unchanged while the traits or their copies use them.

## Composite parameter metadata

Pairs and tuples preserve the type and format of each column independently, including through nested wrappers, registered aggregates and `to_taopq()` conversions.
If the component traits provide a static `type<I>()` or `format<I>()`, the corresponding composite accessor is also static.
An instance-dependent accessor on one column does not affect the other columns.

For example, both calls supply an `oid` and a `bytea` parameter. The first call sends two SQL NULLs.

```c++
using record = std::pair< tao::pq::oid, tao::pq::binary >;
std::optional< record > value;
connection->execute( "SELECT $1, $2", value );

value.emplace( tao::pq::oid::int4, tao::pq::binary{} );
connection->execute( "SELECT $1, $2", value );
```

A static accessor can run at runtime and throw. Even for an empty optional, taoPQ calls static metadata functions during SQL parameter conversion, including when binding a dynamic list or executing a prepared statement.
[Array OID lookup](#array-parameter-types) uses only constant expressions.

## Aggregates

A [registered aggregate](Aggregate-Support.md#registration) supplies parameters in member order.
Match the SQL positions to the members, as in the [insert and query example](Aggregate-Support.md#example).
Each built-in [`char[N]` member](Aggregate-Support.md#character-buffers) supplies one text parameter.

taoPQ selects `parameter_traits` for each member independently.
A specialization for `std::tuple<...>` applies when the tuple is itself a member.
It cannot change how taoPQ binds separate members with the same types.

## Checking parameter support

<details class="custom-block details">
<summary>Definitions of <code>parameter_type</code>, <code>parameter_type_direct</code> and <code>parameter_type_dynamic</code></summary>

```c++
template< typename T >
concept parameter_type_direct
   = ( !internal::character_pointer< std::decay_t< T > >
       || text_type< T > )
     && requires {
           parameter_traits< std::decay_t< T > >(
              std::declval< T >() );
           requires std::same_as<
              decltype( parameter_traits<
                        std::decay_t< T > >::columns ),
              const std::size_t >;
           typename std::integral_constant<
              std::size_t,
              parameter_traits< std::decay_t< T > >::columns >;
           requires(
              parameter_traits< std::decay_t< T > >::columns
              > 0 );
           requires(
              parameter_traits< std::decay_t< T > >::columns
              <= PQ_QUERY_PARAM_MAX_LIMIT );
           requires std::same_as<
              decltype( parameter_traits<
                        std::decay_t< T > >::self_contained ),
              const bool >;
           typename std::bool_constant< parameter_traits<
              std::decay_t< T > >::self_contained >;
           requires internal::has_parameter_columns<
              parameter_traits< std::decay_t< T > > >(
              std::make_index_sequence< parameter_traits<
                 std::decay_t< T > >::columns >() );
        };

template< typename T >
concept parameter_type_dynamic
   = internal::is_parameter< std::remove_cvref_t< T > >
     && !std::is_volatile_v< std::remove_reference_t< T > >;

template< typename T >
concept parameter_type
   = parameter_type_direct< T > || parameter_type_dynamic< T >;
```

</details>

Use `tao::pq::parameter_type<T>` to check a single argument at compile time. In a forwarding function taking `T&&`, use the deduced `T` without removing references or qualifiers.
The concept accepts a fixed-width argument (`parameter_type_direct<T>`) or a non-volatile [dynamic parameter list](Statement.md#dynamic-parameters) (`parameter_type_dynamic<T>`).
These concepts check SQL parameter support. [Array elements and typed COPY fields](#array-and-copy-serialization) have separate serialization requirements.

For fixed-width statements and typed COPY inserts, taoPQ forwards each argument to its traits constructor.
For example, if the constructor accepts only `value&&`, then `parameter_type_direct<value>` holds and `parameter_type_direct<value&>` does not.
Optionals, pairs, nonempty tuples and registered aggregates also check whether each component can construct its traits as supplied by the wrapper.
See the forwarding rules for [optionals](#stdoptional-t-) and [pairs and tuples](#pair-and-tuple-element-access).
Dynamic parameter lists cannot be nested inside a fixed-width parameter.

[Dynamic binding](#argument-access-during-dynamic-binding) normally passes each fixed-width argument to its traits constructor as a const lvalue.
This also applies to the fixed-width arguments in a statement that includes a dynamic list, even an empty one.
A traits constructor accepting only `value&&` cannot bind a `value` directly in either case.
To check a particular combination of arguments, use a `requires` expression with the intended call.

## Custom Data Types

Use `to_taopq()` to convert a value of type `T` to an existing parameter type. Choose one customization for each type.

| Situation | Recommended customization |
|---|---|
| You control the class | A [const member function](#member-functions) |
| You control the type's namespace and want to keep the conversion outside the class | A [free function](#free-functions-and-hidden-friends) in that namespace |
| You control neither the class nor its namespace | A [specialization of `tao::pq::bind<T>`](#binding-a-third-party-type) |
| You need direct control over the encoding | A [specialization of `tao::pq::parameter_traits<T>`](#taopqparameter_traits-t-) |

Make the customization visible in every translation unit before the first use of `T` as a parameter, including compile-time checks.
Put it in a header alongside the type or in a separate conversion header.
See [Testing parameter traits](#testing-parameter-traits) for checks that work with each approach.

### `to_taopq()`

taoPQ calls the conversion with a **const lvalue** of type `T`, even when you pass a mutable object or a temporary.
A conversion that requires `T&` or `T&&` cannot handle this call. `noexcept` is optional.
Providing competing conversions, such as both a member and a `bind<T>` specialization, can make the call ambiguous.

The following examples assume `#include <tao/pq.hpp>`. Each uses `tao::pq::parameter_type<T>` to check registration.

#### Member functions

The expression `value.to_taopq()` must be valid for `const T& value`.
For an ordinary member function, mark it `const` and make it callable without arguments.

```c++
struct order_id
{
   int value;

   [[nodiscard]] auto to_taopq() const noexcept -> int
   {
      return value;
   }
};

static_assert( tao::pq::parameter_type< order_id > );
```

An `order_id` supplies one integer parameter. A conversion can also return a tuple to supply several parameters.

#### Free functions and hidden friends

taoPQ calls `to_taopq(value)` without a namespace qualifier.
Define the function in the type's namespace so [argument-dependent lookup (ADL)➚](https://en.cppreference.com/w/cpp/language/adl) can find it.
The function must accept a const lvalue. Taking `const T&` avoids a copy.

```c++
#include <tuple>

namespace app
{
   struct coordinates
   {
      double x, y, z;
   };

   [[nodiscard]] inline auto to_taopq(
      const coordinates& value ) noexcept
   {
      return std::tie( value.x, value.y, value.z );
   }
}

static_assert( tao::pq::parameter_type< app::coordinates > );
static_assert(
   tao::pq::parameter_traits< app::coordinates >::columns
   == 3 );
```

Each `app::coordinates` supplies three positional parameters in the order `x`, `y`, `z`.

If you control the class, you can instead define `friend auto to_taopq( const T& value )` inside it.
This hidden friend can access private members. ADL finds it without a separate namespace declaration.

Avoid adding overloads to `tao::pq`. Ordinary lookup uses the declarations visible when taoPQ defines its templates.
For `app::coordinates`, an overload added to `tao::pq` after including the library is invisible to those templates, even if a qualified call to `tao::pq::to_taopq(value)` works in your code.

#### Binding a third-party type

```c++
template< typename >
struct bind;
```

Specialize `tao::pq::bind<T>` and provide a static `to_taopq()` callable with `const T&`.
Suppose a third-party header defines `vendor::product_id` as follows.

```c++
namespace vendor
{
   struct product_id
   {
      int number;
   };
}
```

In your conversion header, include the third-party header and define the specialization at global scope.

```c++
template<>
struct tao::pq::bind< vendor::product_id >
{
   [[nodiscard]] static auto to_taopq(
      const vendor::product_id& value ) -> int
   {
      return value.number;
   }
};

static_assert(
   tao::pq::parameter_type< vendor::product_id > );
```

#### Return values and lifetimes

A conversion can return another registered custom type. The conversion chain must eventually produce supported fixed-width parameters.
Each stored result type `R` must satisfy `tao::pq::parameter_type_direct< const R& >`.
Each step can use a `final` specialization of `parameter_traits`. When a conversion returns a value directly, neither that value nor its traits need to be movable.

* A free function, including a hidden friend, must return a value without top-level `const` or `volatile`. A tuple of references such as the result of `std::tie()` is a value.
* The member and `bind<T>` adapters return by value. If your function returns a reference, the adapter must be able to initialize its return value implicitly from that reference.
  This excludes `explicit` constructors when copying from `const U&` or moving from `U&&`. If this initialization fails, the adapter does not participate in overload resolution.

> [!WARNING]
> A view or a tuple of references can borrow from the input. Keep the referenced data alive and unchanged through the call.
> Never return a view or reference to storage that expires when the conversion returns, such as a local string or a copy of the input.

Keep resources needed to destroy the result alive through the call, including the memory resource of a returned `std::pmr::vector`.
A [dynamic parameter list](Statement.md#dynamic-parameters) captures the converted values during binding.

When the adapter stores a composite by value, mutable character buffers in that value retain their [bounded text rules](#zero-bytes-in-text).
If a member or `bind<T>` conversion returns a reference to `char[N]` or `const char[N]`, the adapter applies the [bounded text checks](#zero-bytes-in-text) before returning a borrowed pointer.
Invalid buffers throw `std::invalid_argument`. Character arrays of unknown bound and volatile character arrays are rejected at compile time.
If the conversion itself returns a pointer, the bound is already lost. A null pointer still binds SQL NULL.

Exceptions from custom parameter conversion and metadata functions propagate to the caller, including through optional parameters.
Copying or moving a referenced value can throw even when `to_taopq()` itself is `noexcept`.
A failed `parameter::bind()` or `parameter::reset()` leaves the previous bindings intact.
See [application exceptions](Error-Handling.md#application-exceptions) for the corresponding callback rules.

### Argument access during dynamic binding

When taoPQ binds a pair, tuple or [registered aggregate](#aggregates) through a const reference, ordinary value members are const.
Reference members keep their declared qualification. A `T&` remains a `T&` and a `const T&` remains a `const T&`.
Aggregate members declared `mutable` remain mutable. Mutable character buffers retain their [bounded text rules](#zero-bytes-in-text).

Suppose `x` is a mutable object of copyable type `T` and `parameter_traits<T>` has constructors taking `T&` and `const T&`.

```c++
tao::pq::parameter<> params;
params.bind( x );                // const T& to x
params.bind( std::tuple{ x } );  // const T& to the copy
params.bind( std::tie( x ) );    // T& to x
params.bind(
   std::tie( std::as_const( x ) ) );  // const T& to x
```

Use `std::as_const(x)` when forming the reference if you want the const overload. Making the tuple itself const leaves a `T&` element unchanged.
If the only constructor takes `T&`, `params.bind( x )` fails to compile and `params.bind( std::tie( x ) )` still works.
After binding, the list holds the [captured values](Statement.md#copying-and-combining-lists) even when you used `std::tie()`.

### `tao::pq::parameter_traits< T >`

```c++
template< typename >
struct parameter_traits;
```

taoPQ generates a traits adapter for each [`to_taopq()` conversion](#to_taopq) or [registered aggregate](#aggregates).
The adapter can hold references into its own storage, even when `self_contained` is `true`.
You cannot copy, move or assign generated adapters. The same restriction applies to optional, pair and tuple traits that contain them.
Registration leaves the copy and move semantics of `T` unchanged. Your own traits specializations can support copying and moving.

For a `to_taopq()` conversion, `parameter_traits<T>::result_t` names the stored conversion result type.
The adapter constructs the result and its traits in place. It forwards each column's operations, preserving static access, [type and format](#composite-parameter-metadata) and [array and COPY support](#array-and-copy-serialization).

For direct control over the encoding, specialize `tao::pq::parameter_traits<T>` for your type.
For a [reserved scalar conversion](Headers.md#reserved-scalar-conversions), specialize the traits for a distinct wrapper type instead.
taoPQ also reserves the traits for [encoded arrays returned by `as_array()`](#explicit-array-conversion).

Each specialization must declare or inherit two constants.

* `static constexpr std::size_t columns` gives the expanded width, from 1 to `PQ_QUERY_PARAM_MAX_LIMIT` (65,535) inclusive.
* `static constexpr bool self_contained` tells dynamic binding whether it can retain the traits object independently of the input.

`parameter_type_direct` checks the exact types and requires both values to be usable in constant expressions before it checks individual columns.
References, runtime-initialized constants and values of other types fail the constraint.
For example, `static constexpr auto columns = 1;` deduces `int`. Use `static constexpr std::size_t columns = 1;` instead.

For a direct argument in SQL submission, dynamic binding or typed COPY insertion, taoPQ constructs the traits object in place and accesses it by reference. The traits object need not be copyable or movable.
Keep any storage the traits borrow from you alive and unchanged through the call, including during callbacks.

Set `self_contained` to `true` only when both conditions hold.

* The traits object alone keeps all encoded values valid and unchanged.
* Destroying the traits object is safe after the input and its resources are gone.

Otherwise, set `self_contained` to `false`. Dynamic binding then copies all encoded columns before releasing your traits object.

The `to_taopq()` adapter sets `self_contained` to `true` for `std::string`, which owns the storage its traits borrow.
For other results, the flag is `true` exactly when `result_t` is trivially destructible and `parameter_traits<result_t>::self_contained` is `true`.
If you retain an adapter yourself, keep any resources it needs alive until its destruction.

**Implicit conversions.** A conversion can bind a temporary to a reference parameter of the traits constructor.
For direct bindings with `self_contained == false`, taoPQ keeps that temporary alive while it reads the metadata and copies the encoded bytes.
This includes each directly bound element of [`bind_range()`](Statement.md#binding-a-range).

Suppose `value` has type `T`, which converts to `std::string`, and the traits constructor takes `const std::string&`.

* With `params.bind( value )`, the traits can borrow the temporary string.
* With `params.bind( std::optional{ value } )`, the string can expire as soon as the optional constructs the inner traits.

The same limitation applies inside pairs, tuples, registered aggregates and further implicit conversions of a `to_taopq()` result.
Setting `self_contained` to `false` cannot extend the lifetime of temporaries created inside a wrapper or your own conversion code.
To support composition, borrow stable input storage or store the converted value in the traits. For text, you can also return an owning `std::string` from `to_taopq()`.

For each column `I` starting at zero, a const traits object must provide `type<I>()` returning `tao::pq::oid`, `value<I>()` returning `const char*`, and `format<I>()` and `length<I>()` returning `int`.
The `parameter_type_direct` concept checks these calls and their exact return types for every column.
The accessors need not be `constexpr`. [Array OID lookup](#array-parameter-types) uses `type<0>()` only when it is a static constant expression.
If any check fails, the type and wrappers that depend on it are excluded during overload resolution.
Dynamic binding preserves the type, format and length.
A null pointer from `value<I>()` represents SQL NULL regardless of length.
For an empty value, return a non-null pointer such as `""` and a length of zero.
Text format requires a zero-terminated string.
Binary format requires a nonnegative byte count and copies exactly that many bytes, including embedded zeros.
Check that the byte count fits in an `int` before converting it in custom traits.
For a non-null binary-format parameter, taoPQ rejects a negative `length<I>()` with `std::length_error`.
The reported position counts from `$1` in the statement or parameter list, including earlier bindings and each column of a composite value.
The length is ignored for SQL NULL and zero-terminated text format.

If your specialization uses libpq binary format, supply the exact binary representation expected by the prepared statement's parameter type.
Specializations derived from the built-in byte span traits inherit text format and a zero length. Check overrides that rely on raw bytes.

### Array and COPY serialization

A custom specialization can support SQL alone. Add either or both of these operations to the SQL traits as needed.
taoPQ checks and calls each operation through a const lvalue reference to the traits object. Each operation must return `void`.
It borrows the destination string for the call and must not retain references to its storage.

| Use | Required operation | What to append |
|---|---|---|
| One value inside a PostgreSQL array | `element<0>(std::string&)` | One array element with [quoting and escaping](#array-delimiters), without a separator. Use unquoted `NULL` for SQL NULL. |
| One argument to [typed COPY insertion](Bulk-Transfer.md#writing-rows) | `copy_to<I>(std::string&)` for every column `I` | One escaped field in the default COPY text format, without a separator or newline. Use `\N` for SQL NULL. |

Direct array parameters and [`as_array()`](#explicit-array-conversion) follow this rule for scalar elements at every nesting depth.
The element traits need not be copyable or movable.

Optionals and single-element tuples forward the underlying serialization operations. Even a disengaged optional requires the corresponding operation at compile time.
Pairs, tuples and registered aggregates support typed COPY when all their columns do. Only single-column values can be array elements.
A `to_taopq()` conversion forwards the serialization operations supported by its return type.

For example, if `id` supports SQL and array serialization alone, you can insert a `std::vector<id>` as one COPY field.
The array traits use `element<0>()` for each ID and escape the resulting array literal for COPY.
Inserting an individual `id` requires `copy_to<0>()`.

SQL-only specializations can satisfy `parameter_type_direct<T>`. Specializations with missing or incorrectly typed accessors after column zero fail this check.
Both changes can affect overload resolution in generic code.
If a function inserts a typed COPY row, check the intended call instead of relying on `parameter_type_direct<T>` alone.

```c++
#include <utility>
#include <tao/pq.hpp>

template< typename Writer, typename... Ts >
concept copy_insertable =
   requires( Writer& writer, Ts&&... values ) {
      writer.insert( std::forward< Ts >( values )... );
   };

static_assert(
   copy_insertable< tao::pq::table_writer, int, double > );
static_assert( !copy_insertable<
   tao::pq::nonblocking_table_writer,
   tao::pq::parameter<> > );
```

### Testing parameter traits

Include `<tao/pq.hpp>` and your conversion header in your tests.
The examples throw `std::runtime_error` (from `<stdexcept>`) on failure. You can use your test framework's assertions instead.

This specialization gives [`label`](Result-Type-Conversion.md#taopqresult_traits-t-) the encoding and borrowing rules of [`std::string`](#string-parameters).

```c++
template<>
struct tao::pq::parameter_traits< label >
   : tao::pq::parameter_traits< std::string >
{
   explicit parameter_traits( const label& value )
      : tao::pq::parameter_traits< std::string >(
           value.text )
   {}
};
```

Check the argument types you actually pass, including references and wrappers.
Use the `copy_insertable` concept defined in the [serialization example](#array-and-copy-serialization) to check COPY separately from SQL.

```c++
using label_traits = tao::pq::parameter_traits< label >;
static_assert(
   tao::pq::parameter_type_direct< const label& > );
static_assert( label_traits::columns == 1 );
static_assert( !label_traits::self_contained );
static_assert(
   tao::pq::parameter_type< std::vector< label > > );
static_assert(
   copy_insertable< tao::pq::table_writer, const label& > );
```

Exercise the encoding without a database. Keep the input alive and unchanged while the traits borrow it.
Here the literal text `\N` needs escaping in COPY because an unescaped `\N` means SQL NULL.
Starting with a nonempty buffer also checks that `copy_to()` appends to it.

```c++
const label input{ R"(\N)" };
const label_traits encoded( input );
const char* text = encoded.value< 0 >();

std::string field = "prefix";
encoded.copy_to< 0 >( field );

if( !text || text != input.text
    || field != R"(prefix\\N)" ) {
   throw std::runtime_error( "unexpected label encoding" );
}
```

Checking `parameter_type_direct` alone does not generally instantiate accessor bodies or verify the encoding.
Test the type OID, format, length and value of every column.
Compare binary values by length so the test includes embedded zeros.
If you support arrays, try elements containing the delimiter, quotes and backslashes.

With an open [connection](Getting-Started.md), check that [dynamic binding](Statement.md#dynamic-parameters) captures the original text.
Read it back as a string so a matching error in a custom result conversion cannot hide an encoding error.

```c++
label name{ "Ada" };
tao::pq::parameter<> params;
params.bind( name );

name.text.front() = 'E';

const auto result = connection->execute(
   "SELECT $1", params );
if( result.as< std::string >() != "Ada" ) {
   throw std::runtime_error( "bound label changed" );
}
```

Also try binding `label{ std::string( "a\0b", 3 ) }` to the same list.
Expect [`std::invalid_argument`](#zero-bytes-in-text) and check that the query still returns `"Ada"`.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
