# Requirements

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

<a name="operating-system-support"></a>
<a name="compiler-support"></a>

## At a glance

| Component | Requirement |
|---|---|
| Platforms | Windows, macOS or Linux |
| Minimum compiler versions | Visual Studio 2022, Xcode 16.4, GCC 13 or Clang 18 |
| [Language](#language-requirements) | C++23 or newer with exceptions and RTTI |
| [Building from source](Installation.md#installing-from-source) | CMake 3.25 or newer |
| PostgreSQL client | libpq 17 or newer at build time and runtime |
| [Server](#database-requirements) | PostgreSQL with protocol version 3 |
| [Text encoding](#text-encoding) | UTF-8 for both client and database |

**libpq 17** is the minimum client version. You can connect to older
PostgreSQL servers, including when using [chunked results](Transaction.md#streaming-query-results).

[Install taoPQ](Installation.md) · [Try the tutorial](Getting-Started.md#build-and-run)

## Language requirements

> [!WARNING]
> On macOS, GCC with libstdc++ can lose nested exceptions. Inspecting the cause with `std::rethrow_if_nested()` can then terminate the process.
> See [GCC on macOS](Installation.md#gcc-on-macos) before building taoPQ or an application that uses it.

Keep exceptions and RTTI enabled. The options `-fno-exceptions` and `-fno-rtti` are unsupported.
The old libstdc++ ABI (`_GLIBCXX_USE_CXX11_ABI=0`) is not supported because it lacks `std::string::resize_and_overwrite()`.

## Database requirements

Use [protocol version 3➚](https://www.postgresql.org/docs/current/protocol.html).
All builds support single-row mode, pipelines and chunked results.

The optional [explicit text lengths](Installation.md#explicit-text-lengths) optimization additionally depends on undocumented behavior in the loaded libpq. The minimum version alone cannot guarantee support.

Check the settings below on the session that runs your query. For example, run `SHOW bytea_output` if decoding a binary result fails.

| When | Setting | Required value |
|---|---|---|
| [Every connection](#text-encoding) | `server_encoding`, `client_encoding` | `UTF8` for both |
| Decoding `bytea` results as [`tao::pq::binary`](Binary-Data.md#receiving-binary-data) | `bytea_output` | [`hex`➚](https://www.postgresql.org/docs/current/datatype-binary.html) |
| Sending [arrays with NULL elements](Parameter-Type-Conversion.md#null) | `array_nulls` | `on` (the default) |
| Reading [dates and timestamps](Chrono.md#dates-and-time-zones) as `std::chrono` types | `DateStyle` | `ISO` with any date ordering |
| Reading [intervals](Chrono.md#intervals) as `std::chrono` durations | `IntervalStyle` | `postgres` |

### Text encoding

Use UTF-8 for all text exchanged with PostgreSQL, including SQL statements, identifiers, text parameters and results, notification channels and payloads, and [typed COPY data](Bulk-Transfer.md#copy-format-and-encoding).
Binary data such as `bytea` values can contain arbitrary bytes.

taoPQ [checks both encodings when opening a connection](Connection.md#creating-a-connection).
Keep `client_encoding` set to `UTF8` throughout the session, including in pool initializers.
The [connection pool](Connection-Pool.md#reuse-checks) rechecks the client encoding when validating connections.
taoPQ does not monitor individual statements, transcode text or validate every byte sequence for UTF-8.
Convert text from other encodings before passing it to taoPQ.

<a name="compiler-optionswarnings"></a>

## Compiler warnings

Applications can choose their own warning options.

| Compiler | Options supported by taoPQ |
|---|---|
| [Visual Studio➚](https://docs.microsoft.com/en-us/cpp/build/reference/compiler-option-warning-level) | `/W4` |
| [GCC➚](https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html) | `-pedantic`, `-Wall`, `-Wextra` |
| [Clang➚](https://clang.llvm.org/docs/DiagnosticsReference.html) | `-pedantic`, `-Wall`, `-Wextra`, [`-fms-extensions`➚](https://clang.llvm.org/docs/MSVCCompatibility.html) |

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
