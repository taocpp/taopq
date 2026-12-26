# Requirements

## Operating System Support

* We support:
  * [Windows➚](https://en.wikipedia.org/wiki/Microsoft_Windows).
  * [macOS➚](https://en.wikipedia.org/wiki/MacOS).
  * [Linux➚](https://en.wikipedia.org/wiki/Linux).
* Other systems might work.

Building taoPQ from source requires CMake 3.25 or newer.

## Compiler Support

* We support:
  * [Visual Studio➚](https://en.wikipedia.org/wiki/Microsoft_Visual_Studio) version 2022 or newer.
  * [Xcode➚](https://en.wikipedia.org/wiki/Xcode) version 15 or newer.
  * [GCC➚](https://gcc.gnu.org/) version 13 or newer.
  * [Clang➚](https://clang.llvm.org/) version 16 or newer.
* Other compilers might work.

On macOS, GCC with libstdc++ can lose nested exceptions. Inspecting the cause with `std::rethrow_if_nested()` can then terminate the process.
See [GCC on macOS](Installation.md#gcc-on-macos) before building taoPQ or an application that uses it.

## Language Requirements

* We require [C++23➚](https://en.wikipedia.org/wiki/C%2B%2B23) or newer.
* With libstdc++, taoPQ requires the C++11 ABI (`_GLIBCXX_USE_CXX11_ABI=1`).
  The legacy ABI lacks `std::string::resize_and_overwrite()`.
* We require exception support. The `-fno-exceptions` option is not supported.
* We require RTTI support. The `-fno-rtti` option is not supported.

## Compiler Options/Warnings

* We support Clang's [`-fms-extensions`➚](https://clang.llvm.org/docs/MSVCCompatibility.html) option.
* We support the `/W4` option on [Visual Studio➚](https://docs.microsoft.com/en-us/cpp/build/reference/compiler-option-warning-level).
* We support the `-pedantic`, `-Wall`, and `-Wextra` options on [GCC➚](https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html) and [Clang➚](https://clang.llvm.org/docs/DiagnosticsReference.html).

:point_up: Note that we *support* these options, we don't *require* them to be used.
You can decide which options you want to use in your project, we just try to not get in the way by making sure that our code doesn't generate any of those warnings.

## Database Requirements

* We require libpq 17 or newer at build time and at runtime. All builds support [chunked results➚](https://www.postgresql.org/docs/17/libpq-single-row-mode.html), single-row mode and pipelines.
* This minimum applies to the client library. Chunk mode works with older PostgreSQL servers over protocol version 3.
* Both the database and the client connection must use [UTF-8](#text-encoding).
* For [chrono result conversions](Chrono.md), use ISO date and timestamp output and `IntervalStyle = postgres` for intervals.
* We expect the database to send `BYTEA` data in [`bytea` hex format➚](https://www.postgresql.org/docs/current/datatype-binary.html).
* We expect the database connection to use [protocol version 3➚](https://www.postgresql.org/docs/current/protocol.html).

### Text encoding

Use UTF-8 for all text exchanged with PostgreSQL, including SQL statements, identifiers, text parameters and results, notification channels and payloads, and [typed COPY data](Bulk-Transfer.md#copy-format-and-encoding).
Binary data such as `bytea` values can contain arbitrary bytes.

taoPQ [checks both encodings when opening a connection](Connection.md#creating-a-connection).
Keep `client_encoding` set to `UTF8` throughout the session, including in pool initializers.
The [connection pool](Connection-Pool.md#reuse-checks) rechecks the client encoding when validating connections.
taoPQ does not monitor individual statements, transcode text or validate every byte sequence for UTF-8.
Convert text from other encodings before passing it to taoPQ.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
