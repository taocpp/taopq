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
