# Result Type Conversion

Depending on what type of [statement](Statement.md) was executed, you receive a [result](Result.md) containing a query result set.
Those results then offer conversions to C++ data types through various methods, e.g. `tao::pq::row::as<T>()`.
This chapter discusses the data types that are available by default and how to register your own custom data types when needed.

## Conversion errors

Built-in conversions throw [`tao::pq::conversion_error`](Error-Handling.md#result-errors) when a value cannot be represented by the requested type.
This includes invalid boolean and character values, invalid numeric input, integer range errors, floating-point overflow or underflow to zero, malformed hexadecimal BYTEA values and invalid arrays.
A nonzero floating-point result rounded to a subnormal value or the smallest normal value remains valid.

The same rules apply to ordinary query results and COPY rows. Reading SQL NULL into a type without a `result_traits<T>::null()` function throws `conversion_error`.
Use `std::optional<T>` for nullable values. A malformed non-null value still throws.

Exceptions raised by your own `result_traits<T>` propagate unchanged, including when converting array elements.
You can throw `tao::pq::conversion_error` or a subclass if you want callers to handle your errors together with built-in conversion failures.

## Fundamental Types

By default, the following C++ types are available for use as result types.

* Booleans
  * `bool`
* Character
  * `char` (one non-NUL ASCII character)
* Integral Types
  * `signed char` (8-bit signed integer)
  * `unsigned char` (8-bit unsigned integer)
  * `short`
  * `unsigned short`
  * `int`
  * `unsigned int`
  * `long`
  * `unsigned long`
  * `long long`
  * `unsigned long long`
* Floating Point Types
  * `float`
  * `double`
  * `long double`
* Strings
  * `const char*`
  * `std::string`
  * `std::string_view`
* [Dates, times and intervals](Chrono.md) using `std::chrono`
* [Binary](Binary-Data.md) ([`BYTEA`➚](https://www.postgresql.org/docs/current/datatype-binary.html))
  * `std::vector< std::byte >`
* [`ARRAY`➚](https://www.postgresql.org/docs/current/arrays.html)
  * `std::list< T >`
  * `std::set< T >`
  * `std::unordered_set< T >`
  * `std::vector< T >`

Conversion to `char` requires exactly one byte in the range `0x01` through `0x7f`.
For example, converting `é` to `char` throws `tao::pq::conversion_error`. Use `std::string` to retain the complete UTF-8 character.

## Floating-point results

Conversions to `float`, `double` and `long double` use a decimal point regardless of the application's locale.
The precision and range guarantees assume the default rounding mode (round to nearest). taoPQ leaves the rounding mode unchanged.
Only a minus sign may precede the value. The exponent accepts either sign. Examples include `-1.25`, `.5`, `1.`, `1e+2` and `1e-2`.
The parser preserves negative zero. It accepts `inf`, `-inf`, `infinity`, `-infinity`, `nan` and `-nan` case-insensitively.
NaN payload syntax such as `nan()` or `nan(123)` throws `tao::pq::conversion_error`. Earlier versions could accept these forms depending on the platform.
The same rules apply to individual fields, array elements and typed COPY rows.

The conversion must consume the entire value. Whitespace, decimal commas, hexadecimal input and trailing characters cause a `tao::pq::conversion_error`.
Earlier versions accepted a leading `+`. Reading text such as `+1.25`, `+Infinity` or `+NaN` now throws `tao::pq::conversion_error`.
Remove the leading `+` from such text before conversion. Earlier versions could also accept hexadecimal floating-point text or locale-specific decimal separators.

## Array delimiters

taoPQ selects the delimiter from the C++ element type. It defaults to a comma, so a PostgreSQL `text[]` value of `{a;b,c}` decodes to two strings, `"a;b"` and `"c"`.
For `box[]`, use an element type with a semicolon delimiter so that commas in coordinates stay inside each element.
The [array delimiter example](Parameter-Type-Conversion.md#array-delimiters) shows how to configure both directions with one specialization.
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

### Explicit array bounds

PostgreSQL includes a `[lower:upper]` prefix for each dimension when an array has a lower bound other than one.
taoPQ checks that the number of ranges matches the nesting depth and that each inclusive range matches the number of elements in that dimension.
Malformed bounds, reversed ranges and mismatched lengths throw `tao::pq::conversion_error`.

```c++
const auto result = connection->execute( "SELECT '[-2:-1][0:1]={{10,20},{30,40}}'::int[]" );
const auto values = result.as< std::vector< std::vector< int > > >();
// PostgreSQL element [-2][0] is values[0][0] (10).
// PostgreSQL element [-1][1] is values[1][1] (40).
```

The same conversion applies to COPY rows. Sequence containers preserve element order and discard the original subscripts.
Sending the container back as an array parameter uses PostgreSQL's default lower bound of one.
If you need to retain the original subscripts, select `array_lower(column, dimension)` alongside the array for each dimension.

## Self-contained and borrowed results

A conversion is *self-contained* if its return value remains valid after the input storage is released.
For example, `std::string` copies the text, while `std::string_view` and `const char*` borrow it.
Keep the query result alive for as long as you use any borrowed values, including those inside a container.
[Temporary results](Result.md#temporary-results-and-borrowing) require self-contained conversions. For container methods such as `vector()` and `map()`, this applies to the container's `value_type`.
[Typed iteration](Result.md#typed-iteration) always requires a named result because the view borrows it for later conversions, even when each converted value is self-contained.

```c++
const auto rows = connection->execute( "SELECT name FROM users" );
const auto names = rows.vector< std::string_view >();  // Each view points into rows.

const auto array = connection->execute( "SELECT ARRAY['Ada', 'Grace']" );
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
static_assert( tao::pq::self_contained_result_type< std::optional< std::string > > );
static_assert( !tao::pq::self_contained_result_type< std::pair< int, std::string_view > > );
```

### References in result types

The built-in conversions for pairs, tuples and [registered aggregates](Aggregate-Support.md) reject reference elements and members at compile time.
This includes `T&`, `const T&` and `T&&`, even when the query result stays alive.
For example, converting a field to `std::string` creates a temporary string. A reference to it would dangle as soon as the conversion returns.
Wrapping such a type in an optional or another composite result cannot extend that lifetime.

```c++
using invalid = std::pair< int, const std::string& >;
static_assert( !tao::pq::result_type< invalid > );
static_assert( !tao::pq::result_type< std::optional< invalid > > );

const auto rows = connection->execute( "SELECT 42, 'Ada'" );
const auto owned = rows.as< std::pair< const int, std::string > >();
const auto borrowed = rows.as< std::pair< int, std::string_view > >();
```

The `const int` key is stored by value, as it is in a `std::map`.
The string in `owned` survives destruction of `rows`. The view in `borrowed` points into `rows` and must only be used while `rows` is alive.
The same restriction applies to a `const char*` result. For COPY, use borrowed text only while the [current row](Bulk-Transfer.md#reading-rows) is valid.

These rules apply to reading results. You can still pass a pair or tuple of references, including the tuple returned by `std::tie()`, as a query parameter.

## `std::optional< T >`

Represents a [nullable➚](https://en.wikipedia.org/wiki/Nullable_type) type.

If the result field is NULL, an empty optional is returned.
If the result field is not NULL, the value is converted to `T` and stored in the `std::optional`.

## `std::pair< T, U >`

Returns a `std::pair< T, U >`, hence converts two (or more) neighboring fields from the result's row.
It can read more than two fields when `T` or `U` themselves read more than one field, i.e. converting to `std::pair<int,std::pair<int,int>>` will read three fields from the result's row.

## `std::tuple< Ts... >`

As a generalisation of pairs, tuples read all fields for their individual elements, in order.

## Aggregates

Any suitable aggregate data type can be used as a result type when registered with taoPQ.

```c++
struct my_aggregate
{
   std::string name;
   unsigned age;
   std::string address;
   bool is_pet_owner;
};

template<>
inline constexpr bool tao::pq::is_aggregate< my_aggregate > = true;
```

See [Aggregate Support](Aggregate-Support.md) for more information.

## Custom Data Types

Custom data types can be registered in two different ways, by using a `from_taopq()` function or method, or by specializing the `tao::pq::result_traits` class template.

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

taoPQ will find the class' method, analyze the method's parameters, and convert the result's row accordingly.
The method must have at least one parameter; each parameter will read the required number of fields.

#### Non-Intrusive Placement

If you can't modify the class you could specialize `tao::pq::bind<...>` and place a static `from_taopq()`-method inside the specialization.
The method behaves identical to the intrusive version.

Example for the specialization of `tao::pq::bind<...>`:

```c++
struct some_coordinates
{
   double x,y,z;
};

template<>
struct tao::pq::bind< some_coordinates >
{
   static auto from_taopq( const double x, const double y, const double z ) noexcept
   {
      return some_coordinates{ x, y, z };
   }
};
```

:point_up: Note that unlike [`to_taopq()`](Parameter-Type-Conversion.md), there is no free function version for `from_taopq()` available.
This is due to the fact that the custom data type is not a parameter, but rather the return value.
The parameter list can therefore be identical for multiple custom data types, which could lead to conflicting overloads.
Also, [ADL➚](https://en.cppreference.com/w/cpp/language/adl) would be unavailable as only the parameters' types are considered for ADL.

### Ownership of custom conversions

For both forms of `from_taopq()`, taoPQ infers that the returned value is self-contained when all the converted arguments are self-contained.
You can take a converted argument by reference, for example `from_taopq( const std::string& name )`.
Copy any text you need to keep before the call returns. taoPQ cannot inspect what your custom conversion stores.
A conversion that takes a view and only uses it during parsing can override this conservative inference.
Declare the specialization in the same header as the conversion, before its first use.

```c++
struct text_length
{
   std::size_t bytes;

   static auto from_taopq( std::string_view text ) noexcept -> text_length
   {
      return { text.size() };
   }
};

template<>
inline constexpr bool tao::pq::result_traits_self_contained< text_length > = true;
```

The specialization takes precedence over the inferred value.
Only declare a conversion self-contained if every returned value is independent of the input.
Never retain references to temporary arguments created during conversion.

### `tao::pq::result_traits< T >`

If the above custom data type registration via `from_taopq()` is somehow not sufficient, you can specialize the `tao::pq::result_traits` class template.
For a single field, implement `from( const char* )` to convert a non-null, zero-terminated value.
A specialization without a `self_contained` member defaults to borrowed.
If your existing specialization produces independent values, add `static constexpr bool self_contained = true;` to use it with temporary query results, SQL array elements or COPY collections.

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
};
```

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
