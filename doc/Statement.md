# Statement

Use [positional parameters](#positional-parameters) to pass values separately from the SQL command text.

## `execute()`

Use `execute()` on a transaction, connection, or connection pool to send a statement and wait for its result. For separate send and receive operations, see [Statement Execution](Transaction.md#statement-execution).
The synopsis of the execute methods of those types (`Type` being `tao::pq::transaction`, `tao::pq::connection`, or `tao::pq::connection_pool`) is:

```c++
template< typename... As >
auto Type::execute( const tao::pq::internal::zsv statement, As&&... as ) -> tao::pq::result;
```

For the purposes of this chapter, it makes no difference which `Type` is used.
The method takes the statement itself as its first parameter, followed by additional parameters that will be passed to the SQL statement.
It returns a `tao::pq::result`, documented in the [Result](Result.md) chapter.
If statement execution fails, an exception is thrown as documented in the [Error Handling](Error-Handling.md) chapter.

### `tao::pq::internal::zsv`

The `tao::pq::internal::zsv` type (zero-terminated string view) that is used for the `statement` parameter ensures that you pass a zero-terminated string.
It is a non-owning type which has non-explicit constructor overloads for `const char*` and `const std::string&`.
For safety reasons, there is another overload for `std::nullptr_t` that is deleted.
Note that we do not accept `std::string_view`, as the underlying C-API of `libpq` requires a zero-terminated string.

## Positional Parameters

To reference the parameters you supplied in the statement, you use [positional parameters➚](https://www.postgresql.org/docs/current/sql-expressions.html).
Positional parameters are of the form `$n` where `n` is a number starting at 1.
This example inserts two values into the `users` table.

```c++
tr->execute( "INSERT INTO users ( name, age ) VALUES ( $1, $2 )", "Daniel", 42 );
```

Write placeholders without quotes and pass the original values without SQL escaping. PostgreSQL treats the separately bound values as data even if they contain quotes or other SQL syntax.

```c++
auto find_user( tao::pq::connection& connection, const std::string& name )
{
   return connection.execute( "SELECT name, age FROM users WHERE name = $1", name );
}
```

Placeholders work where SQL expects a value. To vary a table name, column name, or sort direction, select a statement with the desired SQL syntax.

PostgreSQL accepts up to [65,535 parameters per statement](https://www.postgresql.org/docs/17/limits.html).
The limit applies after expanding multi-column values such as pairs and tuples.
For statements with only direct arguments, taoPQ checks the count at compile time.
When combining dynamic lists with other arguments, taoPQ counts their bound positions and throws `std::length_error` before sending an oversized statement. Unused capacity does not count.

## Dynamic parameters

Use `tao::pq::parameter< Max >` to build a parameter list before calling `execute()` or `send()`.
`Max` defaults to 16 and must be between 1 and `PQ_QUERY_PARAM_MAX_LIMIT` (65,535), inclusive.
The static `capacity()` method returns this limit at compile time.
`size()` counts the SQL parameter positions currently bound, including NULLs. A pair of scalar values takes two positions.
`empty()` returns `true` when no positions are bound. All three methods are `noexcept`.

`bind()` appends values in order. `reset()` replaces the current bindings, or clears the list when called without arguments.

```c++
tao::pq::parameter< 4 > params;
params.bind( std::pair( 1, 2 ) );  // size() == 2
params.bind( params );            // 1, 2, 1, 2
params.reset( 42 );               // size() == 1
params.reset();                   // empty() == true
```

Each occurrence of the destination list in the arguments refers to its contents at the start of the call.
For example, `params.reset( params )` preserves the bindings. Copy and move assignment to the same object also leave it unchanged.

**Exception safety.** taoPQ checks capacity before converting arguments and throws `std::length_error` if the complete list would exceed `Max`.
If `bind()` or `reset()` throws, the destination retains its original size and values. You can reuse it immediately.
This guarantee applies to the list itself. An argument passed with `std::move` may already have been moved from when a later conversion fails.

### Copying and combining lists

```c++
tao::pq::parameter< 4 > user( std::string( "Daniel" ), 42 );
auto copy = user;
user.reset();

tao::pq::parameter< 4 > combined( copy, true );
copy.reset();
connection->execute( "INSERT INTO users ( name, age, active ) VALUES ( $1, $2, $3 )", combined );
```

Copies and combined lists share the storage that taoPQ allocated for each binding.
You can append to, reset or destroy the original list without invalidating the other lists.
Move construction and move assignment transfer the list and leave the source empty and reusable.

You can also construct or assign a list from one with a different capacity.
Construction across capacities requires explicit initialization. In the example above, `tao::pq::parameter< 3 > smaller( combined );` works because only the three bound positions need to fit.

**Binding lifetime.** Construction, `bind()` and `reset()` capture each value at binding time.
You can change or destroy the original data after binding, even when you pass a string view, a C string or a binary view.
To send updated values, bind them again.

```c++
std::string name = "Daniel";
tao::pq::parameter params( std::string_view{ name } );
name = "Tom";
connection->execute( "SELECT $1", params );  // Sends Daniel.
params.reset( name );
connection->execute( "SELECT $1", params );  // Sends Tom.
```

Capturing a view copies its data. For large buffers, you can transfer ownership by moving a `std::string` or `tao::pq::binary` into the list.
Dynamic parameters preserve the [SQL type and NULL behavior](Parameter-Type-Conversion.md#null) of the original conversion.

## Multi-Query Commands

Each call to `execute()` accepts a single SQL command, including when you pass zero parameters. To run several commands atomically, call `execute()` separately for each command on the same [transaction](Transaction.md), then commit.

## Prepared Statements

In the [Connection](Connection.md) chapter we have shown how you can prepare (and deallocate) prepared statements.
To execute prepared statements, you simply pass the name of the prepared statement to the `execute()`-method instead of the SQL statement.
This might look like this:

```c++
connection->prepare( "insert_user", "INSERT INTO users ( name, age ) VALUES ( $1, $2 )" );

connection->execute( "insert_user", "Daniel", 42 );
connection->execute( "insert_user", "Tom", 41 );
connection->execute( "insert_user", "Jerry", 29 );
```

The prepared name is registered on the connection that called `prepare()`. When using a pool, keep the same borrowed connection for preparation and execution.

You might also consider wrapping calls to a (prepared) statement in an application-specific wrapper, adding C++'s type safety for the rest of the application that calls that wrapper (and receives the result).

Another idea that we already used in practice is to read the SQL statements from a configuration file.
When you then need to change a statement, e.g. to work around a performance issue with the database or because you renamed a column in the database, all you need to do is adapt the configuration.
No need to recompile the application.

## Type Conversion

The above example also shows that you can use different data types as parameters.
Besides basic types like strings or integers, you can also use more complex types like `std::tuple` which will decay into multiple parameters.
You can even register your own data types to generate one or more parameters from them.
The [Parameter Type Conversion](Parameter-Type-Conversion.md) chapter explains which data types are supported out-of-the-box, and how you can register your own custom data types.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
