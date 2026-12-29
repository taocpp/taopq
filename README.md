# taoPQ — PostgreSQL for modern C++

[![Windows CI](https://github.com/taocpp/taopq/workflows/Windows/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AWindows)
[![macOS CI](https://github.com/taocpp/taopq/workflows/macOS/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AmacOS)
[![Linux CI](https://github.com/taocpp/taopq/workflows/Linux/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3ALinux)
[![Codecov](https://codecov.io/gh/taocpp/taopq/graph/badge.svg?token=jrFgbSi3wY)](https://codecov.io/gh/taocpp/taopq)

taoPQ is a C++23 client library for [PostgreSQL](https://www.postgresql.org/).
Write SQL directly, bind C++ values as parameters and read query results into your own types.
The only library dependency is [libpq](https://www.postgresql.org/docs/current/libpq.html).

**[Documentation](https://taocpp.github.io/taopq/)** · [Getting started](doc/Getting-Started.md) · [Installation](doc/Installation.md) · [How-to guides](doc/How-To.md) · [API reference](doc/API.md) · [Manual](doc/TOC.md)

## Your first query

The [tutorial](example/tutorial/main.cpp) uses [`connection_info()`](example/connection_info.hpp) to read the connection settings.
[Bind application values](doc/Statement.md#positional-parameters) separately from the SQL statement.
The program binds `"Ada"` to `$1` and prints `Hello, Ada`.

<!-- source: example/tutorial/main.cpp -->
```c++
const auto connection = tao::pq::connection::create(
   connection_info() );

const auto result = connection->execute(
   "SELECT 'Hello, ' || $1", "Ada" );
std::cout << result.as< std::string >() << '\n';
```

[Run this query in your own project](doc/Installation.md#run-a-first-query) or [build the tutorial](doc/Getting-Started.md) to try prepared statements, transactions and error recovery.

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

| Task | taoPQ facilities |
|---|---|
| Work with C++ values | [Bind parameters](doc/Parameter-Type-Conversion.md) and [convert results](doc/Result-Type-Conversion.md) using tuples, containers, arrays, [binary data](doc/Binary-Data.md) and [chrono types](doc/Chrono.md). |
| Manage transactions | Use [transactions, savepoints and retries](doc/Transaction.md). |
| Reuse connections | Configure [pool limits, initialization, validation and session reset](doc/Connection-Pool.md). |
| Control I/O | Integrate with [your event loop](doc/Event-Loop.md), set [deadlines](doc/Timeouts.md) and [cancel queries](doc/Cancellation.md). |
| Run queries | [Prepare statements](doc/Prepared-Statements.md), [stream results](doc/Transaction.md#streaming-query-results) and [pipeline commands](doc/Pipeline.md). |
| Transfer bulk data | Read and write rows with [COPY](doc/Bulk-Transfer.md) or [nonblocking COPY](doc/Nonblocking-COPY.md). |
| Use PostgreSQL directly | Work with [LISTEN and NOTIFY](doc/Notifications.md), [large objects](doc/Large-Object.md) and [native libpq handles](doc/Session.md). |
| Diagnose failures | Handle [SQLSTATE-specific exceptions](doc/SQLSTATE.md), enable [structured logging](doc/Logging.md) and [recover after errors](doc/Error-Handling.md). |

## Installation

taoPQ supports Linux, macOS and Windows.
Use C++23 and libpq 17 or newer. The version requirement applies to the client library. Older PostgreSQL servers are supported.
Both the client and the database must use UTF-8.
See [requirements](doc/Requirements.md) for supported toolchains and database settings.

To [install from source](doc/Installation.md#installing-from-source), use CMake 3.25 or newer.
Then link your application against the installed target.

```cmake
find_package(taopq CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE taocpp::taopq)
```

You can also use [FetchContent](doc/Installation.md#using-fetchcontent) or [pkg-config](doc/Installation.md#using-pkg-config).

## Documentation

- [Getting started](doc/Getting-Started.md) · [How-to guides](doc/How-To.md) · [Examples](example/)
- [Ownership, lifetimes and completion](doc/Concepts.md) · [Performance](doc/Performance.md)
- [API reference](doc/API.md) · [Manual](doc/TOC.md) · [Migration guide](doc/Migration.md)

## Development

This README describes the development branch. Before 1.0, releases may introduce incompatible changes.
Check the [release history](https://github.com/taocpp/taopq/releases) and [compatibility policy](doc/Development.md#compatibility) when choosing a version.

[Build and test taoPQ](doc/Development.md) · [Test coverage](doc/Test-Coverage.md)

[![clang-analyze](https://github.com/taocpp/taopq/workflows/clang-analyze/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3Aclang-analyze)
[![clang-tidy](https://github.com/taocpp/taopq/workflows/clang-tidy/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3Aclang-tidy)
[![Sanitizer](https://github.com/taocpp/taopq/workflows/Sanitizer/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3ASanitizer)

## Community

Ask questions in [discussions](https://github.com/taocpp/taopq/discussions), report [issues](https://github.com/taocpp/taopq/issues), submit [pull requests](https://github.com/taocpp/taopq/pulls) or email `taocpp(at)icemx.net`.

## The Art of C++

taoPQ is part of [The Art of C++](https://taocpp.github.io/).

[<img alt="colinh" src="https://avatars.githubusercontent.com/u/113184" width="120">](https://github.com/colinh)
[<img alt="d-frey" src="https://avatars.githubusercontent.com/u/3956325" width="120">](https://github.com/d-frey)
[<img alt="uilianries" src="https://avatars.githubusercontent.com/u/4870173" width="120">](https://github.com/uilianries)

## License

<a href="https://opensource.org/licenses/BSL-1.0"><img align="right" src="https://opensource.org/wp-content/uploads/2009/06/OSIApproved.svg" width="150" hspace="20" alt="Open Source Initiative"></a>

Copyright (c) 2016-2026 Daniel Frey and Dr. Colin Hirsch

taoPQ is certified [Open Source➚](http://www.opensource.org/docs/definition.html) software.
It is [licensed➚](https://pdimov.github.io/blog/2020/09/06/why-use-the-boost-license/) under the [Boost Software License, Version 1.0➚](https://www.boost.org/LICENSE_1_0.txt), reproduced below.

> Boost Software License - Version 1.0 - August 17th, 2003
>
> Permission is hereby granted, free of charge, to any person or organization obtaining a copy of the software and accompanying documentation covered by this license (the "Software") to use, reproduce, display, distribute, execute, and transmit the Software, and to prepare derivative works of the Software, and to permit third-parties to whom the Software is furnished to do so, all subject to the following:
>
> The copyright notices in the Software and this entire statement, including the above license grant, this restriction and the following disclaimer, must be included in all copies of the Software, in whole or in part, and all derivative works of the Software, unless such copies or derivative works are solely in the form of machine-executable object code generated by a source language processor.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, TITLE AND NON-INFRINGEMENT. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR ANYONE DISTRIBUTING THE SOFTWARE BE LIABLE FOR ANY DAMAGES OR OTHER LIABILITY, WHETHER IN CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
