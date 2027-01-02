# taoPQ manual

<a name="table-of-contents"></a>

[Try the tutorial](Getting-Started.md) · [Find a task](How-To.md) · [Look up a type or operation](API.md)

## Getting started

Check the [requirements](Requirements.md) for your toolchain, libpq and database. Choose the path that fits your goal.

- **[Tutorial](Getting-Started.md)** · [Build and run from a checkout](Getting-Started.md#build-and-run) without installing taoPQ. Learn to bind values, handle SQL NULL and recover from a failed insert using a savepoint.
- **[Installation](Installation.md)** · Add taoPQ to your own project and [run a first query](Installation.md#run-a-first-query) without creating any tables.
- **[Examples](../example/README.md)** · Choose a runnable program by task, from a single query to several concurrent operations.

## How-to guides

- [Common tasks](How-To.md) from building a query to recovering from an error
- [Timeouts and deadlines](Timeouts.md) for a statement, checkout or whole request
- [Coroutines](Coroutines.md) for writing asynchronous queries with `co_await`
- [Event loop](Event-Loop.md) for readiness, timers, notifications and multiple connections
- [Framework integrations](Integrations.md) for Boost.Asio, GLib, libevent, libuv and Qt
- [Task groups](Task-Groups.md) for running coroutines with callbacks on an existing event loop
- [Performance](Performance.md) for choosing how to submit and collect work

## Concepts

- [Ownership, lifetimes, blocking and completion](Concepts.md)
- [Callbacks and reentrancy](Callbacks.md) and [thread safety](Connection.md#thread-safety)
- [Failure and recovery](Error-Handling.md#recovery) and [transaction outcomes](Error-Handling.md#transaction-outcomes)

## API reference

The [API index](API.md) maps public names and headers to their contracts. Use the following chapters to browse by subject.

| Subject | Reference |
|---|---|
| Build and version | [Headers and versions](Headers.md) |
| Sessions | [Connection](Connection.md) · [Session state and native access](Session.md) · [Connection pool](Connection-Pool.md) |
| Commands | [Statements and dynamic parameters](Statement.md) · [Prepared statements](Prepared-Statements.md) · [Transactions and streaming](Transaction.md) · [Pipeline mode](Pipeline.md) |
| Values | [Parameter conversion](Parameter-Type-Conversion.md) · [Results and views](Result.md) · [Result conversion](Result-Type-Conversion.md) |
| Data types | [Aggregates](Aggregate-Support.md) · [Dates, times and intervals](Chrono.md) · [Binary data](Binary-Data.md) |
| Data transfer | [COPY](Bulk-Transfer.md) · [Nonblocking COPY](Nonblocking-COPY.md) · [Large objects](Large-Object.md) |
| Cancellation and messages | [Cancellation](Cancellation.md) · [Notices and notifications](Notifications.md) |
| Diagnostics | [Logging](Logging.md) · [Error handling](Error-Handling.md) · [SQLSTATE index](SQLSTATE.md) |

## Migration

[Upgrade an application](Migration.md). Check changes to data interpretation and recovery even when the code still compiles.

## Development

[Contributing](../CONTRIBUTING.md) · [Build and test](Development.md#build-and-test) · [Compatibility](Development.md#compatibility) · [Versioning](Development.md#versioning)

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
