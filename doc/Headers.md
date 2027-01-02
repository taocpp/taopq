# Headers and versions

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use `#include <tao/pq.hpp>` for the standard operations and all built-in conversions.
For [coroutine tasks](Event-Loop.md#composing-attempts-with-coroutines), also include `<tao/pq/task.hpp>`.
Link [`taocpp::taopq`](Installation.md#using-the-installed-package) for the source and generated include directories.

[Check the version](#version-macros) · [Choose individual headers](#choosing-headers) · [Customize conversions](#customizing-taopq)

## Version macros

`<tao/pq/version.hpp>` exposes the version of the taoPQ headers used at compile time.

| Macro | Value |
|---|---|
| `TAO_PQ_VERSION` | String literal in `major.minor.patch` form |
| `TAO_PQ_VERSION_MAJOR` | Integer major version |
| `TAO_PQ_VERSION_MINOR` | Integer minor version |
| `TAO_PQ_VERSION_PATCH` | Integer patch version |

These macros do not identify the loaded libpq or the PostgreSQL server. Check [database requirements](Requirements.md#database-requirements) separately.
Use matching headers and library binaries. [Rebuild dependents when upgrading](Migration.md).

## Choosing headers

Each public header compiles on its own and provides the definitions needed for its own interface.
You can include public headers in any order. Include the headers for the types and conversions you use before their first use in each translation unit.
Transitive includes can change between releases. Headers under `tao/pq/internal/` are excluded from these guarantees.

| What you need | Headers |
|---|---|
| Standard operations and built-in conversions | `<tao/pq.hpp>` |
| [Coroutine tasks](Event-Loop.md#composing-attempts-with-coroutines) | `<tao/pq/task.hpp>` |
| [Task groups (experimental)](Task-Groups.md#choose-a-framework) | Choose the GLib, libevent, libuv or Qt header under `tao/pq/experimental/`. |
| [Direct Asio awaits (experimental)](Integrations.md#awaiting-tasks-in-asio) | `<tao/pq/experimental/boost_asio.hpp>` or `<tao/pq/experimental/asio.hpp>` |
| Connections and transactions | `<tao/pq/connection.hpp>`, `<tao/pq/transaction.hpp>` |
| [Transaction settings](Connection.md#creating-a-database-transaction) and [retry options](Transaction.md#options-and-ownership) | `<tao/pq/transaction_options.hpp>`, `<tao/pq/transaction_retry_options.hpp>` |
| Nonblocking queries | `<tao/pq/query_attempt.hpp>`, `<tao/pq/query_stream.hpp>` |
| Results, rows and fields | `<tao/pq/result.hpp>`, `<tao/pq/row.hpp>`, `<tao/pq/field.hpp>` |
| [Exact column names](Result.md#column-names) | `<tao/pq/exact_name.hpp>` |
| [Exception types](Error-Handling.md#choosing-an-exception-handler) and their diagnostic members | `<tao/pq/exception.hpp>` |
| [Conversion](Result-Type-Conversion.md#diagnostic-fields) or [SQL](Error-Handling.md#structured-diagnostics) diagnostic aggregates alone | `<tao/pq/conversion_diagnostics.hpp>` or `<tao/pq/sql_diagnostics.hpp>` |
| COPY readers, rows and fields | `<tao/pq/table_reader.hpp>`, `<tao/pq/table_row.hpp>`, `<tao/pq/table_field.hpp>` |
| Conversion customization | `<tao/pq/parameter_traits.hpp>`, `<tao/pq/result_traits.hpp>`, `<tao/pq/bind.hpp>` |
| Calendar and clock conversions | `<tao/pq/chrono.hpp>` |

Headers that provide `optional<T>()` include the optional result conversion.
For pair and tuple conversions, include `<tao/pq/result_traits_pair.hpp>` or `<tao/pq/result_traits_tuple.hpp>`, respectively.
The pair conversion also handles map entries in `as_container<C>()`.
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
Before specializing traits, check the [reserved scalar conversions](#reserved-scalar-conversions) and the [restriction on `parameter_traits` for encoded arrays](Parameter-Type-Conversion.md#explicit-array-conversion).

Use composition to extend row and field views or wrap [transaction handles](Transaction.md).
Names in `tao::pq::internal` are implementation details and carry no compatibility guarantees.

### Reserved scalar conversions

taoPQ defines explicit specializations of both `parameter_traits` and `result_traits` for these types.

* `bool`, `char` and `tao::pq::oid`
* The signed and unsigned forms of `char`, `short`, `int`, `long` and `long long`
* `float`, `double` and `long double`
* `const char*`, `std::string` and `std::string_view`

It also defines `parameter_traits` for `char*`, `tao::pq::null_t` and `tao::pq::binary_parameter`, and `result_traits` for `tao::pq::binary`.

Defining any of these specializations again is a compile-time error. A type alias such as `using user_id = int;` names the same type.
For a different conversion, wrap the value in a distinct type and customize that type.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
