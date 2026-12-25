# Large Object

PostgreSQL has a [large object➚](https://www.postgresql.org/docs/current/largeobjects.html) facility, which provides stream-style access to user data that is stored in a special large-object structure.
Streaming access is useful when working with data values that are too large to manipulate conveniently as a whole.

## Synopsis

```c++
namespace tao::pq
{
   enum class oid : Oid  // Oid defined by libpq
   {
      invalid = InvalidOid,  // InvalidOid defined by libpq

      // Built-in PostgreSQL type OIDs omitted.
   };

   class transaction;

   class large_object final
   {
   public:
      static auto create( const std::shared_ptr< transaction >& transaction,
                          const oid desired_id = oid::invalid ) -> oid;

      static void remove( const std::shared_ptr< transaction >& transaction,
                          const oid id );

      template< text_type T >
      static auto import_file( const std::shared_ptr< transaction >& transaction,
                               T&& filename,
                               const oid desired_id = oid::invalid ) -> oid;

      template< text_type T >
      static void export_file( const std::shared_ptr< transaction >& transaction,
                               const oid id,
                               T&& filename );

      large_object( const std::shared_ptr< transaction >& transaction,
                    const oid id,
                    const std::ios_base::openmode m );

      large_object( const large_object& ) = delete;
      large_object( large_object&& other ) noexcept;

      ~large_object();

      void operator=( const large_object& ) = delete;
      auto operator=( large_object&& rhs ) -> large_object&;

      [[nodiscard]] auto is_open() const noexcept -> bool;
      void close();

      auto read( char* data, const std::size_t size ) -> std::size_t;
      auto read( std::nullptr_t, const std::size_t size ) -> std::size_t;
      template< typename T >  // writable byte element
      auto read( T* data, const std::size_t size ) -> std::size_t;
      auto read( const std::span< std::byte > data ) -> std::size_t;

      template< typename R >  // borrowed, contiguous, sized range of writable bytes
      auto read( R&& data ) -> std::size_t;

      void write( const char* data, const std::size_t size );
      void write( const std::byte* data, const std::size_t size );

      void write( std::nullptr_t, const std::size_t size );
      void write( std::nullptr_t );

      template< typename T = binary >
      auto read( const std::size_t size ) -> T;

      template< typename T >
         requires( std::is_object_v< T > && !std::is_volatile_v< T > && sizeof( T ) == 1 )
      void write( const T* data, const std::size_t size );

      template< typename T >  // C strings, sized buffers and contiguous sized ranges of one-byte elements
      void write( T&& data );

      void resize( const std::int64_t size );

      auto seek( const std::int64_t offset, const std::ios_base::seekdir whence ) -> std::int64_t;

      auto tell() const -> std::int64_t;
   };
}
```

Use the current database transaction for large object operations. This can be a transaction from `connection->transaction()` or a current subtransaction, including one started with `direct->subtransaction()`.
A direct transaction itself is rejected even if you issued `BEGIN` manually.

Large object operations use synchronous libpq calls and can block, including during automatic close.
taoPQ's polling callback, client-side timeout and shared deadline do not control these calls. There is no event-loop interface for them.

The constructor, the static functions and the descriptor operations `read()`, `write()`, `resize()`, `seek()` and `tell()` check the transaction before invoking large object logging callbacks or calling the corresponding libpq function.
They leave pending results and active transfers untouched when validation fails.

| Condition | Exception |
|---|---|
| Null transaction pointer | `std::invalid_argument` |
| Missing access mode, unsupported mode flags, invalid seek direction, negative absolute position or negative size | `std::invalid_argument` |
| I/O, resizing or positioning on a closed or moved-from object | `std::logic_error` |
| Direct, completed or non-current transaction | `std::logic_error` |
| Pending results, active COPY, pipeline mode or no database transaction | `std::logic_error` |
| Aborted database transaction | `std::logic_error` |
| Lost connection | `tao::pq::connection_error` |

The static functions borrow the transaction for the call. An open `large_object` shares ownership of the transaction object.
Its descriptor is valid only within that transaction. Prefer [closing it](#closing-a-large-object) before committing or rolling back, especially when using savepoints.

## Exception Guarantees

When taoPQ rejects an argument or descriptor state locally, it leaves the descriptor, position, caller's buffer and database transaction unchanged.
It checks modes, seek arguments and sizes before invoking the corresponding logging callbacks or libpq functions.
Allocating reads validate the request and allocate the destination before starting the transfer.

If a libpq large object operation fails, taoPQ throws [`tao::pq::error`](Error-Handling.md#operational-failures) with the operation name and libpq error message.
The descriptor stays owned by the same C++ object, but the operation may have changed the position, buffer contents or stored data.
A server error can abort the transaction. Roll back the affected transaction or savepoint before continuing.
Rolling back database changes cannot undo writes to a local file by `export_file()`.

## Logging

Configure `log->large_object` on the [connection's logger](Connection.md#logging). Each `.before` callback receives a `const tao::pq::connection&` and the arguments below. Its `.result` callback receives the connection and the return value before taoPQ checks for errors. The callbacks omit data buffers and local filenames.

| Operation | Additional `.before` arguments | `.result` value |
| --- | --- | --- |
| `create`, `import_file` | Requested `oid` | Assigned `oid` or `oid::invalid` on failure |
| `remove`, `export_file` | Object `oid` | Integer status |
| `open` | Object `oid`, `std::ios_base::openmode` | Integer descriptor |
| `close` | Descriptor | Integer status |
| `read`, `write` | Descriptor, requested byte count as `std::size_t` | Actual byte count as `int` |
| `resize` | Descriptor, new size as `std::int64_t` | Integer status |
| `seek` | Descriptor, `std::int64_t` offset, `std::ios_base::seekdir` | New position as `std::int64_t` |
| `tell` | Descriptor | Current position as `std::int64_t` |

Integer results use `-1` for failure. A read at end of file returns zero. The `close` callbacks run only when taoPQ calls `lo_close()`.
Exceptions from logging callbacks are suppressed, including during allocating reads and destructor cleanup.
If automatic close fails, including when another operation prevents it, `log->large_object.destructor_close_failed` receives a `const tao::pq::large_object&` and can inspect the exception with `std::current_exception()`.

## Creating a Large Object

To [create➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-CREATE) a new large object, call

```c++
static auto tao::pq::large_object::create( const std::shared_ptr<tao::pq::transaction>& transaction,
                                           const tao::pq::oid desired_id = tao::pq::oid::invalid ) -> tao::pq::oid;
```

If no desired oid is given, the server will return the oid that was assigned to the new large object.
If you specify a desired oid and that oid is already used, or if any other error occurs, an exception will be thrown.

You can store the returned identifier directly in an SQL `oid` column and read it back as `tao::pq::oid`.
This example assumes a table `documents(id integer primary key, content oid)` and a current transaction `tr`.

```c++
const auto id = tao::pq::large_object::create( tr );
tr->execute( "INSERT INTO documents VALUES ($1, $2)", 42, id );
const auto stored = tr->execute( "SELECT content FROM documents WHERE id = $1", 42 )
                       .as< tao::pq::oid >();
tao::pq::large_object object( tr, stored, std::ios::in );
```

## Removing a Large Object

To [remove➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-UNLINK) a large object from the database, call

```c++
static void tao::pq::large_object::remove( const std::shared_ptr<tao::pq::transaction>& transaction, const tao::pq::oid id );
```

**Close every descriptor for this object on the connection before removing it.**
PostgreSQL invalidates those descriptors on removal and can reuse their numbers within the same transaction.
taoPQ cannot detect this reuse. Even the destructor of an old wrapper could close a newly opened descriptor.
The same precaution applies when calling `lo_unlink` through SQL.

```c++
lo.close();
tao::pq::large_object::remove( tr, id );
```

## Importing a Large Object

To [import➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-IMPORT) an operating system file as a large object, call

```c++
template< tao::pq::text_type T >
auto tao::pq::large_object::import_file( const std::shared_ptr<tao::pq::transaction>& transaction,
                                         T&& filename,
                                         const tao::pq::oid desired_id = tao::pq::oid::invalid ) -> tao::pq::oid;
```

If no desired oid is given, the server will return the oid that was assigned to the new large object.
If you specify a desired oid and that oid is already used, or if any other error occurs, an exception will be thrown.

`import_file()` reads a file on the client machine. Both file operations accept [text arguments](Statement.md#text-arguments).
Both operations now borrow the filename for the call. Keep its storage alive and unchanged, including during logging callbacks, so the operation uses the intended file.
They copy a `std::string_view` for NUL termination using exactly the supplied range. Neither operation consumes an rvalue string.
Invalid text throws `std::invalid_argument` before logging or file access without including the filename.
A literal `nullptr` is rejected at compile time. A null pointer variable is rejected at runtime.
An empty filename is passed to libpq, which reports file errors through `tao::pq::error`.

## Exporting a Large Object

To [export➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-EXPORT) a large object into an operating system file, call

```c++
template< tao::pq::text_type T >
void tao::pq::large_object::export_file( const std::shared_ptr<tao::pq::transaction>& transaction,
                                                const tao::pq::oid id,
                                                T&& filename );
```

`export_file()` writes a file on the client machine and uses the same [filename validation and borrowing rules](#importing-a-large-object) as `import_file()`.

## Opening an Existing Large Object

To [open➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-OPEN) an existing large object for reading or writing, call

```c++
tao::pq::large_object::large_object( const std::shared_ptr<tao::pq::transaction>& transaction,
                                     const tao::pq::oid id,
                                     const std::ios_base::openmode m );
```

Use `std::ios_base::in`, `std::ios_base::out` or both. You may add `std::ios_base::binary` to any of these modes. Large objects always store bytes.
An empty mode, `binary` alone and any other flags (including `app`, `ate`, `trunc` and `noreplace`) throw `std::invalid_argument`.

The initial position is zero. Opening with `out` preserves existing data and PostgreSQL also allows reads through that descriptor.
A read-only descriptor uses the transaction snapshot active when the object was opened. A writable descriptor sees subsequent writes by the current transaction and committed writes by other transactions.
Use `lo.resize( 0 )` to truncate explicitly or `lo.seek( 0, std::ios_base::end )` to position the next write at the current end. Seeking and writing are separate operations and do not provide atomic append.

Moving a large object transfers its descriptor and current file position. The source behaves like a closed object.
Move assignment first closes the destination. If closing throws, both objects retain their original ownership.
After a server error, the transaction may need a rollback before you can retry. Self-move assignment has no effect.
You can assign another large object to a closed or moved-from object.

## Closing a Large Object

`is_open() const noexcept` checks local descriptor ownership without logging or contacting the server.
It returns false after a successful close, a move from the object, completion of the owning transaction or subtransaction, or detected connection loss.
It can still return true during a child transaction, pending command, pipeline or COPY, and in an aborted transaction until rollback.
A failed close retains ownership. Always handle errors from the operation itself. The observer cannot detect removal or descriptor reuse on the server.

Call `close()` explicitly to handle errors from [closing the descriptor➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-CLOSE).
Repeated calls after a successful close have no effect. Closing a moved-from object is also safe.

* After the owning transaction or subtransaction finishes, or the connection is lost, `close()` releases local ownership without sending a command.
  Descriptor operations after transaction completion throw `std::logic_error`, even if another transaction has since opened a descriptor with the same number.
  Use taoPQ's transaction methods to end transactions. Manually ending and restarting a transaction through SQL can make a stale descriptor indistinguishable from a new one.
* While a child transaction, pipeline, COPY operation or pending result prevents closing, `close()` throws `std::logic_error`. Finish that work and retry the close.
* An aborted transaction raises `std::logic_error`. Roll it back before retrying. A native `lo_close()` failure raises `tao::pq::error`.

The destructor attempts the same cleanup and suppresses exceptions. Closing a descriptor does not consume pending results.
Releasing the last owner of a transaction still triggers its usual transaction cleanup.
If cleanup must be skipped or a savepoint has already been released, PostgreSQL can retain the descriptor until the enclosing database transaction ends.

## Buffer Lifetimes and Empty Transfers

`read()` and `write()` borrow buffers only for the duration of the call.
Keep the storage alive and stable for the entire call. Callbacks must avoid changing the contents, resizing the buffer or invalidating its storage.
For a pointer and a byte count, provide at least that many writable or readable bytes, respectively.
A null pointer is valid with a count of zero. For a nonzero count within the transfer limit, a null pointer throws `std::invalid_argument`.

Zero-length transfers still check the descriptor and transaction state.
They leave the position unchanged and skip the libpq transfer and its logging callbacks.
A zero-length read returns zero or an empty result. A zero-length write does nothing.

## Writing Data to a Large Object

To [write➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-WRITE) data to a large object, several methods are available.

```c++
void tao::pq::large_object::write( const char* data, const std::size_t size );
void tao::pq::large_object::write( const std::byte* data, const std::size_t size );

void tao::pq::large_object::write( std::nullptr_t, const std::size_t size );
void tao::pq::large_object::write( std::nullptr_t );

template< typename T >
   requires( std::is_object_v< T > && !std::is_volatile_v< T > && sizeof( T ) == 1 )
void tao::pq::large_object::write( const T* data, const std::size_t size );

template< typename T >  // C strings, sized buffers and contiguous sized ranges of one-byte elements
void tao::pq::large_object::write( T&& data );
```

With a pointer and a size, `write()` writes exactly `size` bytes, including any NULs.
The pointer template accepts non-volatile object types of size one, such as `unsigned char`.

With one argument, the type determines the length.

* A `char*` or `const char*` must point to a NUL-terminated string. Writing stops before the first NUL. A null C string throws `std::invalid_argument`.
* A built-in `char` array must contain a terminator within its bounds. A mutable array may have unused capacity after the first NUL. A const array, including a string literal, must have its only NUL at the end. Violations throw `std::invalid_argument`.
* For other buffers, `write()` uses `std::data(buffer)` and `std::size(buffer)` when the pointer-and-size overloads accept them. The buffer needs no iterators. This rule takes precedence when both buffer protocols apply.
* Otherwise, `write()` accepts contiguous, sized ranges and uses `std::ranges::data(buffer)` and `std::ranges::size(buffer)`. For example, a range with pointer iterators can provide just `begin()` and `end()`.

Both buffer protocols write all reported bytes, including embedded NULs. Elements must be non-volatile objects of size one and can be const.
Examples include `std::string`, `std::string_view`, `std::array<char, N>` and byte spans.
You can pass a temporary owning container because `write()` finishes using the storage before it returns.

If you previously passed a mutable `char` array as a binary buffer, pass its size explicitly to preserve all bytes.

```c++
char buffer[ 8 ] = "abc";
lo.write( buffer );                         // 3 bytes
lo.write( buffer, sizeof( buffer ) );       // 8 bytes
lo.write( std::string_view( "a\0b", 3 ) );  // 3 bytes
```

Each write accepts up to `INT_MAX` bytes. Larger requests throw `std::length_error` before calling libpq.
If libpq reports a short write, taoPQ throws `tao::pq::error` with the actual and requested byte counts.
Some data may already have been written. Roll back the transaction to discard it.

## Reading Data from a Large Object

To [read➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-READ) data from a large object, several methods are available.

```c++
auto tao::pq::large_object::read( char* data, const std::size_t size ) -> std::size_t;
auto tao::pq::large_object::read( std::nullptr_t, const std::size_t size ) -> std::size_t;

template< typename T >  // writable byte element
auto tao::pq::large_object::read( T* data, const std::size_t size ) -> std::size_t;

auto tao::pq::large_object::read( const std::span< std::byte > data ) -> std::size_t;

template< typename R >  // borrowed, contiguous, sized range of writable bytes
auto tao::pq::large_object::read( R&& data ) -> std::size_t;

template< typename T = tao::pq::binary >
auto tao::pq::large_object::read( const std::size_t size ) -> T;
```

The pointer overloads read up to `size` bytes. The range overloads use the current size of a contiguous, sized buffer.
Both accept writable elements of type `std::byte`, `char`, `signed char`, `unsigned char` or `char8_t`. Const or volatile elements, `bool`, enums other than `std::byte` and arbitrary one-byte structs are excluded.
Pass an lvalue such as a built-in array, `std::array`, `std::string`, `std::vector<unsigned char>` or `tao::pq::binary`. Temporary borrowed ranges such as writable subspans also work. Temporary owning containers are rejected.

These overloads return the number of bytes read, which can be smaller than the buffer size. An empty buffer or a read at the end of the object returns zero.
On success the buffer keeps its size and any bytes beyond the returned count remain unchanged. For strings and vectors, use `resize()` before reading. Unused capacity is ignored.
Even for a built-in `char` array, `read()` uses the full extent, preserves embedded NULs and adds no terminator.

```c++
std::array< std::byte, 4096 > buffer;
while( const auto count = lo.read( buffer ) ) {
   process( std::span( buffer ).first( count ) );
}
```

`read<T>( size )` allocates and returns an object of type `T` sized to the bytes actually read. `T` can be one of the following types.

* `std::string`
* [`tao::pq::binary`](Binary-Data.md) aka `std::vector<std::byte>` (the default)

All read overloads reject requests larger than `INT_MAX` bytes with `std::length_error` before allocating a destination or calling libpq.
Use multiple calls to read or write larger objects.

If an error occurs an exception will be thrown.

## Seeking in a Large Object

To change the [current read or write➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-SEEK) location associated with a large object, call

```c++
auto tao::pq::large_object::seek( const std::int64_t offset, const std::ios_base::seekdir whence ) -> std::int64_t;
```

This method moves the descriptor by a signed 64-bit byte offset and returns its new absolute position.
The valid values for `whence` are `std::ios_base::beg` (seek from object start), `std::ios_base::cur` (seek from current position), and `std::ios_base::end` (seek from object end).
An unknown direction or a negative offset from `beg` throws `std::invalid_argument` locally.
PostgreSQL checks relative offsets, including negative values. Seeking before the start with `cur` or `end` raises `tao::pq::error` and can abort the transaction.

## Obtaining the Seek Position of a Large Object

To [obtain➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-TELL) the current read or write location of a large object, call

```c++
auto tao::pq::large_object::tell() const -> std::int64_t;
```

If an error occurs an exception will be thrown.

## Truncating a Large Object

To [truncate➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-TRUNCATE) a large object to a given size, call

```c++
void tao::pq::large_object::resize( const std::int64_t size );
```

The size is a signed 64-bit byte count. Negative sizes throw `std::invalid_argument` locally.
If `size` is greater than the large object's current length, the large object is extended to the specified length with null bytes ('\0').

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
