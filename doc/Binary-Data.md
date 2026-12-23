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

Creating a view borrows the original storage. The view itself performs no encoding.

If you need to pass other data types, you can create a binary view using

```c++
auto tao::pq::to_binary_view( const auto* data, const std::size_t size ) noexcept -> tao::pq::binary_view;

auto tao::pq::to_binary_view( const auto& data ) noexcept
{
   return pq::to_binary_view( std::data( data ), std::size( data ) );
}
```

The first overload requires one-byte elements. It uses `std::as_bytes()` to view the original storage without copying it.
If you already have a span, you can use `std::as_bytes()` directly. For larger elements this exposes their native object representation, including any padding.

Use `tao::pq::to_binary()` with the same arguments when you need an independent copy. For example, changing a byte in `data` affects `view` while `copy` keeps the original bytes.

```c++
std::string data = "abc";
const auto view = tao::pq::to_binary_view( data );
const auto copy = tao::pq::to_binary( data );
data[ 0 ] = 'x';
```

The single-argument overload requires the data type `T` to be a suitable candidate for [`std::data()`➚](https://en.cppreference.com/w/cpp/iterator/data) and [`std::size()`➚](https://en.cppreference.com/w/cpp/iterator/size), which requires the data to be stored in a contiguous block of memory.
We do not offer any convenience methods to create binary data from distributed data structures, i.e. `std::list<std::byte>` is not supported.

## Receiving Binary Data

When receiving binary data, a non-owning view is insufficient, so we return `tao::pq::binary` instead.
In some cases, alternatives are offered, e.g. you may provide a buffer that the data is written to.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
