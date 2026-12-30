# <a href="https://taocpp.github.io/taopq/"><img src="website/logo.svg" alt="taoPQ" width="160" align="middle"></a> — PostgreSQL for modern C++

[![Windows CI](https://github.com/taocpp/taopq/workflows/Windows/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AWindows)
[![macOS CI](https://github.com/taocpp/taopq/workflows/macOS/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3AmacOS)
[![Linux CI](https://github.com/taocpp/taopq/workflows/Linux/badge.svg)](https://github.com/taocpp/taopq/actions?query=workflow%3ALinux)
[![Codecov](https://codecov.io/gh/taocpp/taopq/graph/badge.svg?token=jrFgbSi3wY)](https://codecov.io/gh/taocpp/taopq)

taoPQ is a C++23 client library for [PostgreSQL](https://www.postgresql.org/).
Write SQL directly, bind C++ values as parameters and read query results into your own types.
The only library dependency is [libpq](https://www.postgresql.org/docs/current/libpq.html) 17 or newer. Older PostgreSQL servers are supported.

## [Explore the taoPQ documentation ↗](https://taocpp.github.io/taopq/)

[Getting started](https://taocpp.github.io/taopq/dev/Getting-Started.html) · [Installation](https://taocpp.github.io/taopq/dev/Installation.html) · [How-to guides](https://taocpp.github.io/taopq/dev/How-To.html) · [API reference](https://taocpp.github.io/taopq/dev/API.html) · [Manual](https://taocpp.github.io/taopq/dev/TOC.html)

The website covers the development branch. For the version in this checkout, see the [Markdown manual](doc/TOC.md).

## Your first query

An empty connection string uses libpq defaults and environment variables.
[Bind application values](https://taocpp.github.io/taopq/dev/Statement.html#positional-parameters) separately from the SQL. This query binds `"Ada"` to `$1` and prints `Hello, Ada`.

<!-- source: doc/Installation.md -->
```c++
const auto connection = tao::pq::connection::create( "" );

const auto result = connection->execute(
   "SELECT 'Hello, ' || $1", "Ada" );
std::cout << result.as< std::string >() << '\n';
```

[Run the complete program in your own project](https://taocpp.github.io/taopq/dev/Installation.html#run-a-first-query) or [try the tutorial from a checkout](https://taocpp.github.io/taopq/dev/Getting-Started.html#build-and-run) without installing taoPQ.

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

See the [complete example](example/aggregate_readers/main.cpp), [aggregate support](https://taocpp.github.io/taopq/dev/Aggregate-Support.html) and [custom conversions](https://taocpp.github.io/taopq/dev/Result-Type-Conversion.html#custom-data-types).

## Features

| Task | taoPQ facilities |
|---|---|
| Work with C++ values | [Bind parameters](https://taocpp.github.io/taopq/dev/Parameter-Type-Conversion.html) and [convert results](https://taocpp.github.io/taopq/dev/Result-Type-Conversion.html) using tuples, containers, arrays, [binary data](https://taocpp.github.io/taopq/dev/Binary-Data.html) and [chrono types](https://taocpp.github.io/taopq/dev/Chrono.html). |
| Manage transactions | Use [transactions, savepoints and retries](https://taocpp.github.io/taopq/dev/Transaction.html). |
| Reuse connections | Configure [pool limits, initialization, validation and session reset](https://taocpp.github.io/taopq/dev/Connection-Pool.html). |
| Control I/O | Integrate with [your event loop](https://taocpp.github.io/taopq/dev/Event-Loop.html), set [deadlines](https://taocpp.github.io/taopq/dev/Timeouts.html) and [cancel queries](https://taocpp.github.io/taopq/dev/Cancellation.html). |
| Run queries | [Prepare statements](https://taocpp.github.io/taopq/dev/Prepared-Statements.html), [stream results](https://taocpp.github.io/taopq/dev/Transaction.html#streaming-query-results) and [pipeline commands](https://taocpp.github.io/taopq/dev/Pipeline.html). |
| Transfer bulk data | Read and write rows with [COPY](https://taocpp.github.io/taopq/dev/Bulk-Transfer.html) or [nonblocking COPY](https://taocpp.github.io/taopq/dev/Nonblocking-COPY.html). |
| Use PostgreSQL directly | Work with [LISTEN and NOTIFY](https://taocpp.github.io/taopq/dev/Notifications.html), [large objects](https://taocpp.github.io/taopq/dev/Large-Object.html) and [native libpq handles](https://taocpp.github.io/taopq/dev/Session.html). |
| Diagnose failures | Handle [SQLSTATE-specific exceptions](https://taocpp.github.io/taopq/dev/SQLSTATE.html), enable [structured logging](https://taocpp.github.io/taopq/dev/Logging.html) and [recover after errors](https://taocpp.github.io/taopq/dev/Error-Handling.html). |

## Installation

On Linux, macOS or Windows, check the [requirements](https://taocpp.github.io/taopq/dev/Requirements.html)
and [install from source](https://taocpp.github.io/taopq/dev/Installation.html#installing-from-source).
Link your application against the installed CMake target.

```cmake
find_package(taopq CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE taocpp::taopq)
```

You can also use [FetchContent](https://taocpp.github.io/taopq/dev/Installation.html#using-fetchcontent) or [pkg-config](https://taocpp.github.io/taopq/dev/Installation.html#using-pkg-config).

## Documentation

[Documentation website ↗](https://taocpp.github.io/taopq/) · [Examples](https://taocpp.github.io/taopq/dev/Examples.html) · [Ownership, lifetimes and completion](https://taocpp.github.io/taopq/dev/Concepts.html) · [Performance](https://taocpp.github.io/taopq/dev/Performance.html) · [Migration guide](https://taocpp.github.io/taopq/dev/Migration.html)

## Development

This README describes the development branch. Before 1.0, releases may introduce incompatible changes.
Check the [release history](https://github.com/taocpp/taopq/releases) and [compatibility policy](doc/Development.md#compatibility) when choosing a version.

[Contributing](CONTRIBUTING.md) · [Build and test taoPQ](doc/Development.md#build-and-test) · [Maintenance notes](maintenance/README.md)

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
