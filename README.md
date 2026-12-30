# <a href="https://taocpp.github.io/taopq/"><img src="website/logo.svg" alt="taoPQ" width="160" align="middle"></a> — PostgreSQL for modern C++

[![Windows CI](https://github.com/taocpp/taopq/workflows/Windows/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AWindows)
[![macOS CI](https://github.com/taocpp/taopq/workflows/macOS/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AmacOS)
[![Linux CI](https://github.com/taocpp/taopq/workflows/Linux/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3ALinux)

taoPQ is a C++23 client library for [PostgreSQL](https://www.postgresql.org/).
Write SQL directly, bind C++ values as parameters and read query results into your own types.
The only library dependency is [libpq](https://www.postgresql.org/docs/current/libpq.html) 17 or newer. Older PostgreSQL servers are supported.

[Documentation](https://taocpp.github.io/taopq/) · [Getting started](doc/Getting-Started.md) · [Installation](doc/Installation.md) · [Examples](example/README.md) · [API reference](doc/API.md)

The website covers the development branch. For the version in this checkout, see the [Markdown manual](doc/TOC.md).

## Your first query

An empty connection string uses libpq defaults and environment variables.
This query [binds](doc/Statement.md#positional-parameters) `"Ada"` to `$1` and prints `Hello, Ada`.

<!-- source: doc/Installation.md -->
```c++
const auto connection = tao::pq::connection::create( "" );

const auto result = connection->execute(
   "SELECT 'Hello, ' || $1", "Ada" );
std::cout << result.as< std::string >() << '\n';
```

[Run the complete program in your own project](doc/Installation.md#run-a-first-query) or [try the tutorial from a checkout](doc/Getting-Started.md#build-and-run) without installing taoPQ.

## Work with your own types

Register a struct once at namespace scope to use it for both parameters and results.

<!-- source: example/aggregate_readers/main.cpp -->
```c++
struct reader
{
   std::string name;
   std::optional< std::string > city;
};

template<>
inline constexpr bool tao::pq::is_aggregate< reader > = true;
```

Reuse the connection above. You need permission to create temporary tables.
`INSERT ... RETURNING` inserts both readers and returns their rows in one statement.

<!-- source: example/aggregate_readers/main.cpp -->
```c++
connection->execute(
   "CREATE TEMP TABLE readers (name text, city text)" );

const auto rows = connection->execute(
   "INSERT INTO readers (name, city) "
   "VALUES ($1, $2), ($3, $4) "
   "RETURNING name, city",
   reader{ "Ada", "London" },
   reader{ "Grace", std::nullopt } );
const auto readers = rows.vector< reader >();
```

Each `reader` supplies two parameters in member order.
The same order maps the returned columns into a `std::vector<reader>`.
Grace's city goes to PostgreSQL as SQL `NULL` and comes back as an empty `std::optional`.

See the [complete example](example/aggregate_readers/main.cpp), [aggregate support](doc/Aggregate-Support.md) and [custom conversions](doc/Result-Type-Conversion.md#custom-data-types).

## Features

| Feature | Support |
|---|---|
| Type conversion | Standard types, aggregates, optionals, arrays, binary data, chrono types and [custom conversions](doc/Headers.md#customizing-taopq) |
| [Transactions](doc/Transaction.md) | Savepoints and automatic retries |
| [Connection pooling](doc/Connection-Pool.md) | Limits, initialization, validation and session reset |
| Query execution | [Prepared statements](doc/Prepared-Statements.md), [streaming](doc/Transaction.md#streaming-query-results) and [pipelines](doc/Pipeline.md) |
| Asynchronous I/O | [Event-loop integration](doc/Event-Loop.md), [deadlines](doc/Timeouts.md) and [cancellation](doc/Cancellation.md) |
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

Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the [Boost Software License, Version 1.0](LICENSE_1_0.txt).
