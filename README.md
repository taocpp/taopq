# <a href="https://taocpp.github.io/taopq/"><img src="website/logo.svg" alt="taoPQ" width="160" align="absmiddle"></a> — PostgreSQL for modern C++

[![Windows CI](https://github.com/taocpp/taopq/workflows/Windows/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AWindows)
[![macOS CI](https://github.com/taocpp/taopq/workflows/macOS/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AmacOS)
[![Linux CI](https://github.com/taocpp/taopq/workflows/Linux/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3ALinux)

taoPQ is a C++23 client library for [PostgreSQL](https://www.postgresql.org/).
Write SQL directly, bind C++ values as parameters and read query results into your own types.
Use [coroutines](doc/Coroutines.md) to run queries asynchronously with your existing event loop.
The only library dependency is [libpq](https://www.postgresql.org/docs/current/libpq.html) 17 or newer. Older PostgreSQL servers are supported.

> **Development in progress**
>
> We are currently refactoring substantial parts of taoPQ, including the public API.
> Expect frequent breaking changes on `main`.
> If you depend on taoPQ, we recommend pinning a release or a known-good commit.

[Documentation](https://taocpp.github.io/taopq/) · [Getting started](doc/Getting-Started.md) · [Installation](doc/Installation.md) · [Examples](example/README.md) · [API reference](doc/API.md)

The website covers the development branch. For the version in this checkout, see the [Markdown manual](doc/TOC.md).

## Your first query

Replace `taopq_demo` with your database name or pass `""` to use libpq defaults.
This program [binds](doc/Statement.md#positional-parameters) `"Ada"` to `$1` and prints `Hello, Ada`.

<!-- source: doc/Installation.md -->
```c++
#include <iostream>
#include <string>

#include <tao/pq.hpp>

auto main() -> int
{
   const auto connection = tao::pq::connection::create(
      "dbname=taopq_demo" );

   const auto result = connection->execute(
      "SELECT 'Hello, ' || $1", "Ada" );

   std::cout << result.as< std::string >() << '\n';
}
```

[Build this program](doc/Installation.md#run-a-first-query) or [run the tutorial from a checkout](doc/Getting-Started.md#build-and-run).
The tutorial catches and reports exceptions that would terminate this minimal program.

## The same query with coroutines

With `<tao/pq/task.hpp>`, you can await both the connection and the query.

<!-- source: doc/Coroutines.md -->
```c++
auto greet( std::string info ) -> tao::pq::task< std::string >
{
   const auto c = co_await tao::pq::connection::connect_start( info );
   const auto result = co_await c->execute_start(
      "SELECT 'Hello, ' || $1", "Ada" );
   co_return result.as< std::string >();
}
```

Calling `greet()` creates a task. [Run it on your event loop](doc/Coroutines.md#running-the-task) without tying the query code to a framework.

## Work with your own types

Include `<array>`, `<optional>` and `<vector>`. In the [first program](#your-first-query), place this registration before `main()` to use `reader` for both parameters and results.

<!-- source: example/aggregate_readers/main.cpp -->
```c++
struct reader
{
   std::string name;
   std::optional< std::string > city;
};

// Each reader supplies two parameters in member order.
template<>
inline constexpr bool tao::pq::is_aggregate< reader > = true;
```

Add the following code inside `main()`, after the greeting. You need permission to create temporary tables.
`INSERT ... RETURNING` inserts both readers and returns their rows in one statement.

<!-- source: example/aggregate_readers/main.cpp -->
```c++
connection->execute(
   "CREATE TEMP TABLE readers (name text, city text)" );

// std::nullopt writes SQL NULL and reads back as an empty optional.
const std::array input{
   reader{ "Ada", "London" },
   reader{ "Grace", std::nullopt }
};
tao::pq::parameter params;
const auto rows = params.bind_rows( input );
const auto inserted = connection->execute(
   "INSERT INTO readers (name, city) VALUES " + rows + " RETURNING name, city",
   params );

const auto readers = inserted.as_container< std::vector< reader > >();
```

[`bind_rows()`](doc/Statement.md#inserting-several-rows) binds both readers and returns `($1, $2), ($3, $4)`.
`as_container` converts each returned row to a `reader` in column order and collects the values in a vector.

See the [complete example](example/aggregate_readers/main.cpp), [aggregate support](doc/Aggregate-Support.md) and [custom conversions](doc/Result-Type-Conversion.md#custom-data-types).

## Features

| Feature | Support |
|---|---|
| Type conversion | Standard types, aggregates, optionals, arrays, binary data, chrono types and [custom conversions](doc/Headers.md#customizing-taopq) |
| [Transactions](doc/Transaction.md) | Savepoints and automatic retries |
| [Connection pooling](doc/Connection-Pool.md) | Limits, initialization, validation and session reset |
| Query execution | [Prepared statements](doc/Prepared-Statements.md), [streaming](doc/Transaction.md#streaming-query-results) and [pipelines](doc/Pipeline.md) |
| Asynchronous I/O | [Coroutines](doc/Coroutines.md), [event-loop integration](doc/Event-Loop.md), [deadlines](doc/Timeouts.md) and [cancellation](doc/Cancellation.md) |
| Bulk transfer | [Synchronous COPY](doc/Bulk-Transfer.md) and [nonblocking COPY](doc/Nonblocking-COPY.md) |
| PostgreSQL | [LISTEN/NOTIFY](doc/Notifications.md), [large objects](doc/Large-Object.md) and [native libpq access](doc/Session.md) |
| Diagnostics | [SQLSTATE-specific exceptions](doc/SQLSTATE.md) and [structured logging](doc/Logging.md) |

## Installation

Before 1.0, releases may introduce incompatible changes. Check the [release history](https://github.com/taocpp/taopq/releases) and [compatibility policy](doc/Development.md#compatibility) when choosing a version.

On Linux, macOS or Windows, check the [requirements](doc/Requirements.md)
and [install from source](doc/Installation.md#installing-from-source).
Link your application against the installed CMake target.

```cmake
find_package(taopq CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE taocpp::taopq)
```

You can also use [FetchContent](doc/Installation.md#using-fetchcontent) or [pkg-config](doc/Installation.md#using-pkg-config).

## Community and development

[Discussions](https://github.com/taocpp/taopq/discussions) · [Issues](https://github.com/taocpp/taopq/issues) · [Contributing](CONTRIBUTING.md) · [Build and test](doc/Development.md#build-and-test) · [Maintenance notes](maintenance/README.md)

taoPQ is part of [The Art of C++](https://taocpp.github.io/).

## License

Copyright (c) 2016-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the [Boost Software License, Version 1.0](LICENSE_1_0.txt).
