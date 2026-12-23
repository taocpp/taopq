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

      void close();

      auto read( char* data, const std::size_t size ) -> std::size_t;
      auto read( std::nullptr_t, const std::size_t size ) -> std::size_t;
      auto read( std::byte* data, const std::size_t size ) -> std::size_t;
      auto read( const std::span< std::byte > data ) -> std::size_t;

      void write( const char* data, const std::size_t size );
      void write( const std::byte* data, const std::size_t size );

      void write( std::nullptr_t, const std::size_t size );
      void write( std::nullptr_t );

      template< typename T = binary >
      auto read( const std::size_t size ) -> T;

      template< typename T >
         requires( sizeof( T ) == 1 && !std::is_volatile_v< T > )
      void write( const T* data, const std::size_t size );

      template< typename T >  // C strings and sized buffers of one-byte elements
      void write( T&& data );

      void resize( const std::int64_t size );

      auto seek( const std::int64_t offset, const std::ios_base::seekdir whence ) -> std::int64_t;

      auto tell() const -> std::int64_t;
   };
}
```

Use the current database transaction for large object operations. This can be a transaction from `connection->transaction()` or a current subtransaction, including one started with `direct->subtransaction()`.
A direct transaction itself is rejected even if you issued `BEGIN` manually.

The constructor, the static functions and the descriptor operations `read()`, `write()`, `resize()`, `seek()` and `tell()` check the transaction before invoking large object logging callbacks or calling the corresponding libpq function.
They leave pending results and active transfers untouched when validation fails.

| Condition | Exception |
|---|---|
| Null transaction pointer | `std::invalid_argument` |
| Descriptor operation on a closed or moved-from object | `std::logic_error` |
| Direct, completed or non-current transaction | `std::logic_error` |
| Pending results, active COPY, pipeline mode or no database transaction | `std::logic_error` |
| Aborted database transaction | `std::logic_error` |
| Lost connection | `tao::pq::connection_error` |

The static functions borrow the transaction for the call. An open `large_object` shares ownership of the transaction object.
Its descriptor is valid only within that transaction. Prefer [closing it](#closing-a-large-object) before committing or rolling back, especially when using savepoints.

## Exception Guarantees

When taoPQ rejects an argument or descriptor state locally, it leaves the descriptor, position, caller's buffer and database transaction unchanged.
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
They validate and copy the filename before logging or accessing the file. Changing the original storage in a callback cannot redirect the operation.
A view supplies exactly its specified range. Invalid text throws `std::invalid_argument` without including the filename.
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

`export_file()` writes a file on the client machine and uses the same [filename validation and copying rules](#importing-a-large-object) as `import_file()`.

## Opening an Existing Large Object

To [open➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-OPEN) an existing large object for reading or writing, call

```c++
tao::pq::large_object::large_object( const std::shared_ptr<tao::pq::transaction>& transaction,
                                     const tao::pq::oid id,
                                     const std::ios_base::openmode m );
```

The mode `m` bits control whether the object is opened for reading (`std::ios_base::in`), writing (`std::ios_base::out`), or both.
If an error occurs an exception will be thrown.

Moving a large object transfers its descriptor and current file position. The source behaves like a closed object.
Move assignment first closes the destination. If closing throws, both objects retain their original ownership.
After a server error, the transaction may need a rollback before you can retry. Self-move assignment has no effect.
You can assign another large object to a closed or moved-from object.

## Closing a Large Object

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
   requires( sizeof( T ) == 1 && !std::is_volatile_v< T > )
void tao::pq::large_object::write( const T* data, const std::size_t size );

template< typename T >  // C strings and sized buffers of one-byte elements
void tao::pq::large_object::write( T&& data );
```

With a pointer and a size, `write()` writes exactly `size` bytes, including any NULs.
The pointer template accepts other one-byte element types, such as `unsigned char`.

With one argument, the type determines the length.

* A `char*` or `const char*` must point to a NUL-terminated string. Writing stops before the first NUL. A null C string throws `std::invalid_argument`.
* A built-in `char` array must contain a terminator within its bounds. A mutable array may have unused capacity after the first NUL. A const array, including a string literal, must have its only NUL at the end. Violations throw `std::invalid_argument`.
* Other buffers with `std::data()`, `std::size()` and one-byte elements write their full contents. This includes `std::string`, `std::string_view`, `std::array<char, N>` and byte spans.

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
auto tao::pq::large_object::read( std::byte* data, const std::size_t size ) -> std::size_t;
auto tao::pq::large_object::read( const std::span< std::byte > data ) -> std::size_t;

template< typename T = tao::pq::binary >
auto tao::pq::large_object::read( const std::size_t size ) -> T;
```

The pointer overloads read up to `size` bytes. The span overload uses `data.size()` and accepts a writable byte array, a `tao::pq::binary` or a subspan.
These overloads return the number of bytes read, which can be smaller than the buffer size. An empty buffer or a read at the end of the object returns zero.
The buffer keeps its size and any bytes beyond the returned count remain unchanged.

```c++
std::array< std::byte, 4096 > buffer;
while( const auto count = lo.read( buffer ) ) {
   process( std::span( buffer ).first( count ) );
}
```

The method template returns an object of type `T` sized to the bytes actually read. `T` can be one of the following types.

* `std::string`
* [`tao::pq::binary`](Binary-Data.md) aka `std::vector<std::byte>`

All read overloads reject requests larger than `INT_MAX` bytes with `std::length_error` before allocating a destination or calling libpq.
Use multiple calls to read or write larger objects.

If an error occurs an exception will be thrown.

## Seeking in a Large Object

To change the [current read or write➚](https://www.postgresql.org/docs/current/lo-interfaces.html#LO-SEEK) location associated with a large object, call

```c++
auto tao::pq::large_object::seek( const std::int64_t offset, const std::ios_base::seekdir whence ) -> std::int64_t;
```

This method moves the current location pointer for the large object to the new location specified by `offset`.
The valid values for `whence` are `std::ios_base::beg` (seek from object start), `std::ios_base::cur` (seek from current position), and `std::ios_base::end` (seek from object end).
The return value is the new location pointer.

If an error occurs an exception will be thrown.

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

If `size` is greater than the large object's current length, the large object is extended to the specified length with null bytes ('\0').

If an error occurs an exception will be thrown.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
