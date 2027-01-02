# Binary Data

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

PostgreSQL stores binary data either as a field with the [`BYTEA`➚](https://www.postgresql.org/docs/current/datatype-binary.html) data type or as a [large object➚](https://www.postgresql.org/docs/current/largeobjects.html).

Large Objects in taoPQ have their own representation discussed in the [Large Object](Large-Object.md) chapter.

To keep embedded NULs, bind a byte view and read back an owning value. With an [open connection](Connection.md#creating-a-connection) named `conn`, this preserves all three bytes.

```c++
const std::string input( "a\0b", 3 );

const auto result = conn->execute(
   "SELECT $1", tao::pq::to_binary_view( input ) );
const auto bytes = result.as< tao::pq::binary >();
```

[Bind bytes](#binary-parameters) · [Choose the wire format](#binary-wire-format) · [Borrow a buffer](#ranges-and-lifetimes) · [Read bytes](#receiving-binary-data)

## The [`BYTEA`➚](https://www.postgresql.org/docs/current/datatype-binary.html) Data Type

PostgreSQL text values cannot contain NUL.
Use `BYTEA` for arbitrary byte sequences, including embedded NULs and invalid UTF-8.

## C++ Binary Data

taoPQ represents individual bytes with [`std::byte`➚](https://en.cppreference.com/w/cpp/types/byte).
`binary` owns its bytes. `binary_view` borrows them for read-only access.

```c++
using binary = std::vector< std::byte >;
using binary_view = std::span< const std::byte >;
```

## Binary parameters

Pass a `tao::pq::binary` or `tao::pq::binary_view` to bind a PostgreSQL `bytea` value.
The same conversion accepts `std::vector<std::byte>` with any allocator and `std::array` or `std::span` of `std::byte` or `const std::byte` with any extent.
An empty buffer represents an empty value. Use `tao::pq::null` or a disengaged optional for SQL NULL.
By default, taoPQ sends hexadecimal text. To skip hexadecimal encoding, use the [binary wire format](#binary-wire-format).

```c++
const auto id = conn->prepare(
   "echo_bytes", "SELECT $1::bytea" );
const std::string input( "a\0b", 3 );

const auto result = conn->execute(
   id, tao::pq::to_binary_view( input ) )
   .as< tao::pq::binary >();
```

The parameter traits read the input during conversion and own a NUL-terminated hexadecimal string.
With [explicit text lengths](Parameter-Type-Conversion.md#explicit-text-lengths) enabled, direct binding supplies the encoded byte count to libpq, including the `\x` prefix and excluding the terminator.
The three bytes in this example become `\x610062`. Conversion can allocate and uses two characters per byte plus the two-character prefix.
Keep the input valid and unchanged through conversion. [Dynamic parameters](Statement.md#dynamic-parameters) retain the encoded value at binding time.

For ordinary SQL, taoPQ supplies the `bytea` type. You can pass a fixed-size buffer directly, without a cast or a view.

```c++
constexpr std::array tag{ std::byte{ 0 }, std::byte{ 255 } };
const auto result = conn->execute( "SELECT $1", tag );
const auto bytes = result.as< tao::pq::binary >();
```

A `std::vector` of these tags binds as `bytea[]`. In typed COPY, `writer.insert( tag )` writes one `bytea` field.
`std::array<unsigned char, N>` binds as an SQL array. Use [`to_binary_view()`](#ranges-and-lifetimes) to send its bytes instead.

For [prepared statements](Statement.md#prepared-statements), PostgreSQL establishes parameter types before it receives any values.
Use `$1::bytea` when the prepared SQL supplies no other type information.
Arrays and typed COPY escape the leading backslash for their respective input formats. [Raw COPY](Bulk-Transfer.md#writing-raw-data) sends the supplied bytes directly.

If you [specialize `parameter_traits`](Parameter-Type-Conversion.md#taopqparameter_traits-t-), taoPQ selects the conversion separately for each byte array, vector and span type.
For example, `binary_view` is an alias for `std::span<const std::byte>`. Specializing its traits leaves mutable spans, fixed-extent spans, byte arrays and byte vectors unchanged.

### Binary wire format

Use `tao::pq::binary_parameter(buffer)` from `<tao/pq/parameter_traits.hpp>` to send one `bytea` parameter in libpq's binary format.

```c++
template< internal::binary_range R >
   requires std::ranges::borrowed_range< R >
explicit binary_parameter( R&& value );
```

For an input of `n` bytes, the parameter payload is `n` bytes instead of `2 * n + 2`. Result conversion is unchanged.

**For a prepared statement, you must ensure that the parameter type is `bytea`.**
For ordinary SQL, taoPQ supplies the `bytea` OID. Prepared execution uses the type established at preparation, and taoPQ does not query or check it.
A mismatch can silently change the value. For example, an `integer` parameter can interpret the four ASCII digits `1234` as the number `825373492`.

Both calls below return `3`, counting the embedded zero.

```c++
const std::string input( "a\0b", 3 );
const auto bytes = tao::pq::binary_parameter( input );

const auto direct = conn->execute(
   "SELECT octet_length($1)", bytes )
   .as< int >();

const auto id = conn->prepare(
   "byte_count", "SELECT octet_length($1::bytea)" );
const auto prepared = conn->execute( id, bytes ).as< int >();
```

The explicit constructor accepts the same [ranges as `to_binary_view()`](#ranges-and-lifetimes), including temporary spans. It rejects temporary owning containers.
For a [character array](#character-arrays), it includes the entire extent. For a pointer and a byte count, wrap `to_binary_view(ptr, count)`.
An empty range sends a zero-length value. A disengaged `std::optional<tao::pq::binary_parameter>` sends SQL NULL.

If you construct `parameter_traits<binary_parameter>` directly, pass a `binary_parameter`. The traits reject implicit conversions to the wrapper.
The wrapper, its copies and its parameter traits borrow the buffer. Keep the storage valid while using them.
When passing the wrapper to a statement, keep the bytes alive and unchanged through the call, including callbacks.
This also applies when you pass a [dynamic list](Statement.md#combining-input-lists) in the same call.
After `send()` returns, you can reuse or destroy the buffer without waiting for results, even before you call `sync()` on a [pipeline](Pipeline.md).
Binding the wrapper into a list copies the raw bytes. You can reuse the buffer as soon as `bind()` returns.
Conversion throws `std::length_error` if the byte count exceeds `INT_MAX`.

Use unwrapped byte arrays, vectors or spans for array elements and typed COPY fields. The wrapper only supports SQL parameters.

## Passing Binary Data

Use `tao::pq::to_binary_view()` to borrow bytes or `tao::pq::to_binary()` to make an independent copy. Both helpers preserve the raw bytes without encoding them.

```c++
std::string data = "abc";
const auto view = tao::pq::to_binary_view( data );
const auto copy = tao::pq::to_binary( data );

data[ 0 ] = 'x';  // View starts with x, copy with a.
```

<details class="custom-block details">
<summary><code>to_binary(range) → binary</code></summary>

```c++
template< internal::binary_element T >
[[nodiscard]] auto to_binary( const T* data,
                              const std::size_t size ) -> binary;
[[nodiscard]] inline auto to_binary( std::nullptr_t,
                                     const std::size_t size )
   -> binary;
template< internal::binary_range R >
[[nodiscard]] auto to_binary( R&& value ) -> binary;
```

</details>

<details class="custom-block details">
<summary><code>to_binary_view(range) → binary_view</code></summary>

```c++
template< internal::binary_element T >
[[nodiscard]] auto to_binary_view( const T* data,
                                   const std::size_t size )
   -> binary_view;
[[nodiscard]] inline auto to_binary_view( std::nullptr_t,
                                          const std::size_t size )
   -> binary_view;
template< internal::binary_range R >
   requires std::ranges::borrowed_range< R >
[[nodiscard]] auto to_binary_view( R&& value ) -> binary_view;
```

</details>

### Ranges and lifetimes

Both helpers accept contiguous, sized ranges of non-volatile one-byte elements. Examples include strings, byte vectors, spans and built-in arrays.
For larger elements, use `std::as_bytes()` on a span explicitly. This exposes the native object representation, including any padding.

Keep the storage alive and its address valid while using a view. Destruction or reallocation of the original buffer can invalidate the view.
`to_binary_view()` accepts lvalues and temporary borrowed ranges such as `std::string_view` and `std::span`.
Passing a temporary span or string view does not extend the lifetime of the storage it references.
`to_binary()` also accepts temporary owning containers. It copies their bytes without moving from the input.

```c++
const std::string source = "abcdef";
const auto part = tao::pq::to_binary_view(
   std::string_view( source ).substr( 1, 3 ) );

const auto owned = tao::pq::to_binary(
   std::string( "abc" ) );

// Compile-time error
// tao::pq::to_binary_view( std::string( "abc" ) );
```

### Character arrays

Both helpers use the entire array extent, including embedded zeros, a final terminator and any unused capacity.
Initialize every byte you intend to expose. Supply a count or a shorter view to exclude trailing storage.

```c++
char buffer[ 8 ] = "abc";
auto all = tao::pq::to_binary_view( buffer );  // 8 bytes
auto text = tao::pq::to_binary_view( buffer, 3 );  // 3 bytes

auto literal = tao::pq::to_binary( "abc" );  // 4 bytes
auto bytes = tao::pq::to_binary(
   std::string_view( "abc" ) );  // 3 bytes
```

### Pointers and errors

Pass a pointer with an explicit byte count. The caller must provide a valid range of at least that many bytes.
Both helpers accept a null pointer with zero size and return an empty result. A null pointer with a positive size throws `std::invalid_argument`.
These rules apply to both typed pointers and `nullptr`.

Exceptions from range accessors propagate to the caller. Copying can also throw if the vector cannot accommodate or allocate the requested storage.

## Receiving Binary Data

Read a `bytea` result as an owning `tao::pq::binary`. Decoding the text representation requires separate storage.
If conversion fails, check [`bytea_output`](Requirements.md#database-requirements) on the same connection. The decoder expects hex output with a `\x` prefix.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
