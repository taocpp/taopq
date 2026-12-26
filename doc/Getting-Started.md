# Getting Started

Before we start with taoPQ, we'd like to point you to the excellent [PostgreSQL documentation➚](https://www.postgresql.org/docs/current/index.html).
We will assume that you are familiar with PostgreSQL and SQL in general, so we will *not* explain what a certain SQL statement does in the database.

Getting started with taoPQ is straightforward. A minimal program looks as follows:

```c++
#include <iostream>
#include <string>

#include <tao/pq.hpp>

int main()
{
   const auto connection = tao::pq::connection::create( "dbname=template1" );
   const auto result = connection->execute( "SELECT version()" );
   std::cout << result.as< std::string >() << std::endl;
   return 0;
}
```

Let's walk through the above code and explain some basic principles, gradually expanding our understanding of taoPQ.

We recommend `#include <tao/pq.hpp>` for the complete public API and all built-in conversions.
You can also [include individual headers](#choosing-headers).

Starting with `tao::pq::connection::create("dbname=template1")`, we can see that the `tao::pq::connection` class has a static `create()`-method.
You provide a single parameter, the [connection string➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-CONNSTRING), and the method then returns a `std::shared_ptr<tao::pq::connection>` that holds the connection object it opened.
The reason why connections (and several other objects in taoPQ) are handled via smart pointers will be explained later.
Note that you can use `auto` as shown above to simplify your code.

A connection has an `execute()`-method which can be used to run SQL statements.
The `execute()`-method returns a result object directly; `tao::pq::result` objects are not handled via smart pointers.

As the statement we just executed was a `SELECT` statement, the result contains a set of rows containing the data returned from the `SELECT` statement.
The above shows a simple way of converting a result set that contains only a single row with a single column into a C++ `std::string`.
Of course, there are more sophisticated ways to retrieve and convert result data when you have multiple rows and columns, which will be shown later.

Congratulations, you now can write simple programs with taoPQ.

## Choosing headers

Each public header compiles on its own and provides the definitions needed for its own interface.
You can include public headers in any order. Include the headers for the types and conversions you use before their first use in each translation unit.
Transitive includes can change between releases. Headers under `tao/pq/internal/` are excluded from these guarantees.

| What you need | Headers |
|---|---|
| Complete API | `<tao/pq.hpp>` |
| Connections and transactions | `<tao/pq/connection.hpp>`, `<tao/pq/transaction.hpp>` |
| Results, rows and fields | `<tao/pq/result.hpp>`, `<tao/pq/row.hpp>`, `<tao/pq/field.hpp>` |
| COPY readers, rows and fields | `<tao/pq/table_reader.hpp>`, `<tao/pq/table_row.hpp>`, `<tao/pq/table_field.hpp>` |
| Conversion customization | `<tao/pq/parameter_traits.hpp>`, `<tao/pq/result_traits.hpp>`, `<tao/pq/bind.hpp>` |
| Calendar and clock conversions | `<tao/pq/chrono.hpp>` |

Named helpers such as `optional<int>()`, `pair<int, int>()` and `tuple<int, int>()` include their corresponding result conversions.
For additional conversions, include the appropriate `parameter_traits_*.hpp` or `result_traits_*.hpp` header for `optional`, `pair`, `tuple`, `array` or `aggregate`.
For example, to read a PostgreSQL integer array from a row, use the following headers.

```c++
#include <tao/pq/row.hpp>
#include <tao/pq/result_traits_array.hpp>

#include <vector>

auto numbers( const tao::pq::row& row )
{
   return row.as< std::vector< int > >();
}
```

## Customizing taoPQ

For SQL parameters, [choose a `to_taopq()` customization](Parameter-Type-Conversion.md#custom-data-types) or specialize `parameter_traits` for direct control over encoding.
For values read from PostgreSQL, [provide `from_taopq()` or specialize `result_traits`](Result-Type-Conversion.md#custom-data-types).
If you cannot modify the type or its namespace, you can specialize `tao::pq::bind<T>` to provide either or both conversions.

Use composition to extend row and field views or wrap [transaction handles](Transaction.md).
Names in `tao::pq::internal` are implementation details and carry no compatibility guarantees.

## Next Steps

The following chapters are good next steps to get to know taoPQ:

* The [Connection](Connection.md) chapter goes into more detail on the methods offered by `tao::pq::connection`, introduces transactions, and explains why some objects in taoPQ are managed via smart pointers.
* The [Transaction](Transaction.md) chapter explains in more detail how taoPQ handles transactions, enforces correct transaction ordering and nesting, and which transaction types are supported.
* The [Statement](Statement.md) chapter provides more information on how to send statements and parameters.
* The [Result](Result.md) chapter explains what types of results exist, how to access the data they contain, and how to convert results into C++ types, including containers.

* The [Installation](Installation.md) chapter explains how to install taoPQ.
* The [Requirements](Requirements.md) chapter lists our requirements and assumptions about the used server and protocol versions, encoding support, etc.

## Advanced Topics

* [Timeouts and deadlines](Timeouts.md) explains how to limit lock waits, statement execution and client socket waits, and how to recover after expiry.
* The [Error Handling](Error-Handling.md) chapter explains how errors are communicated to the application and gives general guidance on handling error scenarios.
* The [Parameter Type Conversion](Parameter-Type-Conversion.md) chapter explains which C++ data types can be used as parameters when executing SQL statements, how NULL values are mapped to C++ data types, and how you can extend the supported types by registering your own.
* The [Result Type Conversion](Result-Type-Conversion.md) chapter explains which C++ data types can be extracted from results, how you can extend the supported types by registering your own, and how to use `tao::pq::result`'s API effectively.
* The [Binary Data](Binary-Data.md) chapter explains the support for PostgreSQL's [`BYTEA`➚](https://www.postgresql.org/docs/current/datatype-binary.html) data type in taoPQ and some design decisions regarding the C++ interface.

* The [Connection Pool](Connection-Pool.md) chapter explains how a connection pool can improve your application's performance, especially with multi-threaded workloads. The connection pool offers features that simplify the handling of borrowed connections.
* The [Bulk Transfer](Bulk-Transfer.md) chapter explains how we support high-speed [bulk data transfer➚](https://www.postgresql.org/docs/current/sql-copy.html) to or from the server.
* The [Large Object](Large-Object.md) chapter provides access to PostgreSQL's [large object➚](https://www.postgresql.org/docs/current/largeobjects.html) facility.
* The [Performance](Performance.md) chapter provides tips for improving your application's performance and highlights some gotchas you might encounter when using taoPQ.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
