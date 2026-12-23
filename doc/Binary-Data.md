# Binary Data

PostgreSQL stores binary data either as a field with the [`BYTEA`➚](https://www.postgresql.org/docs/current/datatype-binary.html) data type or as a [large object➚](https://www.postgresql.org/docs/current/largeobjects.html).

Large Objects in taoPQ have their own representation discussed in the [Large Object](Large-Object.md) chapter.

## The [`BYTEA`➚](https://www.postgresql.org/docs/current/datatype-binary.html) Data Type

taoPQ requires [UTF-8](Requirements.md#text-encoding) for text. PostgreSQL text values cannot contain NUL.
Use `BYTEA` for arbitrary byte sequences, including embedded NULs and invalid UTF-8.

## C++ Binary Data

The individual bytes are represented by [`std::byte`➚](https://en.cppreference.com/w/cpp/types/byte).
As no single C++ data type suits all cases for binary data, we support several options.

We mostly represent binary data with `tao::pq::binary` and `tao::pq::binary_view`.
`tao::pq::binary` owns its bytes in a `std::vector<std::byte>`. `tao::pq::binary_view` is a read-only `std::span<const std::byte>`.

## Binary parameters

Pass a `tao::pq::binary` or `tao::pq::binary_view` to bind a PostgreSQL `bytea` value. Mutable and read-only byte spans of any extent are supported.
An empty vector or span represents an empty value. Use `tao::pq::null` or a disengaged optional for SQL NULL.

```c++
const auto id = conn->prepare( "echo_bytes", "SELECT $1::bytea" );
const std::string input( "a\0b", 3 );
const auto result = conn->execute( id, tao::pq::to_binary_view( input ) ).as< tao::pq::binary >();
```

The parameter traits read the input during conversion and own a NUL-terminated hexadecimal string.
The three bytes in this example become `\x610062`. Conversion can allocate and uses two characters per byte plus the two-character prefix.
Keep the input valid and unchanged through conversion. [Dynamic parameters](Statement.md#dynamic-parameters) retain the encoded value at binding time.

Ordinary SQL specifies the `bytea` type explicitly. For [prepared statements](Statement.md#prepared-statements), PostgreSQL uses the parameter type established during preparation. Use `$1::bytea` when the SQL context leaves the type unclear.
Arrays and typed COPY escape the leading backslash for their respective input formats. [Raw COPY](Bulk-Transfer.md#writing-raw-data) sends the supplied bytes directly.

**Migration** — Earlier versions sent byte vectors and spans using libpq's binary format. An incompatible prepared statement could interpret the bytes as a binary integer or boolean.
The new text representation prevents that interpretation. PostgreSQL still accepts the hexadecimal string for a prepared `text` parameter, and types such as `integer` and `boolean` reject it as invalid input.
Check the [encoded size limit](Parameter-Type-Conversion.md#parameter-lengths) and review any [parameter logging](Connection.md#logging-query-parameters).

## Passing Binary Data

Use `tao::pq::to_binary_view()` to borrow bytes or `tao::pq::to_binary()` to make an independent copy. Both helpers preserve the raw bytes without encoding them.

```c++
std::string data = "abc";
const auto view = tao::pq::to_binary_view( data );
const auto copy = tao::pq::to_binary( data );
data[ 0 ] = 'x';  // The view now starts with 'x'. The copy still starts with 'a'.
```

### Ranges and lifetimes

Both helpers accept contiguous, sized ranges of non-volatile one-byte elements. Examples include strings, byte vectors, spans and built-in arrays.
For larger elements, use `std::as_bytes()` on a span explicitly. This exposes the native object representation, including any padding.

Keep the storage alive and its address valid while using a view. Destruction or reallocation of the original buffer can invalidate the view.
`to_binary_view()` accepts lvalues and temporary borrowed ranges such as `std::string_view` and `std::span`.
Passing a temporary span or string view does not extend the lifetime of the storage it references.
`to_binary()` also accepts temporary owning containers. It copies their bytes without moving from the input.

```c++
const std::string source = "abcdef";
const auto part = tao::pq::to_binary_view( std::string_view( source ).substr( 1, 3 ) );
const auto owned = tao::pq::to_binary( std::string( "abc" ) );
// tao::pq::to_binary_view( std::string( "abc" ) );  // Rejected at compile time.
```

### Character arrays

Both helpers use the entire array extent, including embedded zeros, a final terminator and any unused capacity.
Initialize every byte you intend to expose. Supply a count or a shorter view to exclude trailing storage.

```c++
char buffer[ 8 ] = "abc";
auto all = tao::pq::to_binary_view( buffer );                  // 8 bytes
auto text = tao::pq::to_binary_view( buffer, 3 );              // 3 bytes
auto literal = tao::pq::to_binary( "abc" );                    // 4 bytes
auto bytes = tao::pq::to_binary( std::string_view( "abc" ) );  // 3 bytes
```

### Pointers and errors

Pass a pointer with an explicit byte count. The caller must provide a valid range of at least that many bytes.
Both helpers accept a null pointer with zero size and return an empty result. A null pointer with a positive size throws `std::invalid_argument`.
These rules apply to both typed pointers and `nullptr`.

Exceptions from range accessors propagate to the caller. Copying can also throw if the vector cannot accommodate or allocate the requested storage.

**Migration** — For a temporary owning buffer, keep it in a named variable before taking a view or use `to_binary()` for an independent copy.
For a custom buffer with only `data()` and `size()`, pass those arguments explicitly.
The view overloads no longer promise `noexcept`.

## Receiving Binary Data

When receiving binary data, a non-owning view is insufficient, so we return `tao::pq::binary` instead.
In some cases, alternatives are offered, e.g. you may provide a buffer that the data is written to.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
