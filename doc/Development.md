# Development

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

[Contributing](../CONTRIBUTING.md) · [Unit tests](#unit-tests) · [Full suite](#full-suite) · [Documentation](#checking-documentation) · [Warnings](#compiler-warnings) · [Formatting](#formatting) · [Compatibility](#compatibility) · [Versioning](#versioning)

## Build and test

Run commands from the repository root.
Install the [build requirements](Requirements.md#at-a-glance), including the libpq development files.

CTest comes with CMake. The presets use CMake's default generator, typically Unix Makefiles on macOS and Linux or Visual Studio on Windows.
To opt into Ninja, set `CMAKE_GENERATOR=Ninja` before the first configure.
With [GCC on macOS](Installation.md#gcc-on-macos), add `-DCMAKE_VISIBILITY_INLINES_HIDDEN=ON` to the configure step. Use separate configure, build and test commands to pass this option.
If you have several PostgreSQL installations, [select libpq](Installation.md#selecting-libpq) with `cmake --fresh --preset dev -DTAOPQ_PG_CONFIG=/path/to/pg_config` before running the workflow.

### Unit tests

You can build and run the unit tests without a PostgreSQL server.

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev -L unit
```

The `dev` preset builds a Debug configuration in `build/dev` with strict warnings treated as errors.
It builds integration tests and examples too. To skip building them, see
[build options](../maintenance/Testing.md#build-options).

### Full suite

> [!WARNING]
> Set `TAOPQ_TEST_CONNECTION_STRING` to a libpq connection string or URI for a dedicated PostgreSQL database. Integration tests create and drop tables.

If the variable is missing, empty or contains only whitespace, integration tests fail before connecting.
CTest also runs the examples against this database, overriding any standalone `TAOPQ_CONNECTION_STRING`.
With a local server and a role allowed to create databases, run the following from the repository root. Skip `createdb` if you already have a dedicated test database.

```sh
createdb taopq_test
export TAOPQ_TEST_CONNECTION_STRING='dbname=taopq_test'
cmake --workflow --preset dev
```

The workflow configures, builds and runs all tests, including examples.
The build and test presets use up to four jobs in parallel.

### Running selected tests

After changing code, rebuild with `cmake --build --preset dev` before running CTest.
Integration tests and examples require the [test database](#full-suite).

```sh
ctest --preset dev -L unit
ctest --preset dev -L integration
ctest --preset dev -L example -V
ctest --preset dev -R '^transaction$'
ctest --preset dev --rerun-failed
```

### Troubleshooting database tests

If many tests fail immediately, read the first error with `ctest --preset dev -L integration -V --stop-on-failure`.
For `missing "=" after "taopq_test_db"`, the value is a bare database name.
Use a connection string in the shell that starts CTest. Replace `taopq_test_db` with your test database name.
Keep connection strings out of logs. [Review diagnostics](Error-Handling.md#reporting-errors) before sharing test output.

```sh
export TAOPQ_TEST_CONNECTION_STRING='dbname=taopq_test_db'
ctest --preset dev --rerun-failed
```

For a database-free check, run `ctest --preset dev -L unit`.
See [test coverage](../maintenance/Test-Coverage.md) for what each group exercises.

## Checking documentation

From the repository root, run the local documentation checks with Python 3.8 or later. No third-party modules are required.

```sh
python3 test/check_docs.py
```

The check validates local links and heading targets, manual navigation, public header coverage and marked C++ excerpts against their source files.
It skips remote links and unmarked excerpts. Keep fenced code within 80 columns, except literal output marked with `text`.

See [Examples and excerpts](../maintenance/Testing.md#examples-and-excerpts) to register an example or link a code block to its source.
For a local preview and the full [CI checks](../.github/workflows/documentation.yml),
follow the [website instructions](../website/README.md).

## Compiler warnings

| Compiler | Options supported by taoPQ |
|---|---|
| [Visual Studio➚](https://docs.microsoft.com/en-us/cpp/build/reference/compiler-option-warning-level) | `/W4` |
| [GCC➚](https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html) | `-pedantic`, `-Wall`, `-Wextra` |
| [Clang➚](https://clang.llvm.org/docs/DiagnosticsReference.html) | `-pedantic`, `-Wall`, `-Wextra`, [`-fms-extensions`➚](https://clang.llvm.org/docs/MSVCCompatibility.html) |

## Formatting

Use clang-format 22.x or 23.x locally with the repository's [`.clang-format`](../.clang-format).
CI uses the latest available 23.x release. If the results differ, follow CI.

Run this check from the repository root to verify all tracked C++ files without modifying them.

```sh
git ls-files -z -- '*.hpp' '*.cpp' |
   xargs -0 clang-format --dry-run --Werror
```

## Compatibility

Before 1.0, releases can introduce incompatible changes. Check the [migration guide](Migration.md) when upgrading.
From 1.0, taoPQ preserves source, behavioral and build compatibility within each stable major version.
This covers public headers, APIs, customization points, version macros and documented build interfaces.

Documented public requirements and guarantees are commitments. Stronger preconditions, weaker guarantees, higher minimum requirements and dropped support break compatibility, even through documentation alone.

Calls that meet the documented requirements, including calls in generic code, must remain valid and preserve their documented semantics.
Return types are guaranteed unless documented as unspecified. For unspecified types, callers can rely on documented properties, operations and relationships with other types.

Signatures and overload sets may change within these limits. Compatibility covers taking a function's address, relying on its exact type or selecting a specific overload only where explicitly guaranteed.
For functions intended for use through pointers, the API reference specifies the guaranteed function or member function pointer types.

taoPQ may strengthen guarantees, for example by adding `noexcept` to a non-virtual function or adding `constexpr`, while preserving supported uses and documented behavior.
Unless explicitly guaranteed, callers cannot rely on the absence of these properties.

New warnings, including those from `[[nodiscard]]` or `[[deprecated]]`, may cause builds that treat warnings as errors to fail. Such warnings do not break compatibility.
[Versioning](#versioning) governs when features and deprecations may be introduced.

Internal headers and `tao::pq::internal` are excluded. Transitive includes and exact diagnostic wording can change unless guaranteed.
The headers under `tao/pq/experimental/`, including [direct Asio awaits](Integrations.md#awaiting-tasks-in-asio) and [task groups](Task-Groups.md), are also excluded. These integrations can change or stop working in any release of taoPQ or the framework.

Binary compatibility across versions is not guaranteed. Rebuild taoPQ and dependent code with matching headers.

## Versioning

taoPQ follows [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html) for its public API, documented behavior and build requirements.
From 1.0, patch releases contain compatible fixes, minor releases add compatible features or deprecations, and major releases allow breaking changes.

CMake generates the version macros exposed by `tao/pq/version.hpp`, the CMake package version and `taopq.pc` from the top-level CMake project version.
Use the `taocpp::taopq` target to pick up both the source and generated headers.
For 0.x releases, a versioned CMake request must match the major, minor and patch (`ExactVersion`). Avoid version ranges for 0.x because CMake checks only the lower endpoint with this policy.
From 1.0, the package accepts the requested version or a newer release within the same major version (`SameMajorVersion`).
An explicit `EXACT` request requires the specified version. An unversioned request skips the version check.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
