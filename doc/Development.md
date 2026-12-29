# Development

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

[Contributing](../CONTRIBUTING.md) · [Unit tests](#unit-tests) · [Full suite](#full-suite) · [Documentation](#checking-documentation) · [Formatting](#formatting) · [Compatibility](#compatibility) · [Versioning](#versioning)

## Build and test

Run commands from the repository root.
Install the [build requirements](Requirements.md), including the development files for libpq 17 or newer.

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
> Set `TAOPQ_TEST_DATABASE` to a libpq connection string or URI for a dedicated UTF-8 PostgreSQL database. Integration tests create and drop tables.

If the variable is missing, empty or contains only whitespace, integration tests fail before connecting.
With a local server and a role allowed to create databases, run the following from the repository root. Skip `createdb` if you already have a dedicated test database.

```sh
createdb -E UTF8 taopq_test
export TAOPQ_TEST_DATABASE='dbname=taopq_test'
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
Use a connection string in the shell that starts CTest. The example below assumes an existing, dedicated UTF-8 test database.
Keep connection strings out of logs. [Review diagnostics](Error-Handling.md#reporting-errors) before sharing test output.

```sh
export TAOPQ_TEST_DATABASE='dbname=taopq_test_db'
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
Keep fenced code within 80 columns, except literal output marked with `text`.
For a local preview and the full [CI checks](../.github/workflows/documentation.yml),
follow the [website instructions](../website/README.md).

### Examples and excerpts

Keep a complete example in `example/` and register it in [CMake](../example/CMakeLists.txt).
Use the [shared connection helper](../example/connection_info.hpp) so CTest requires a dedicated database and standalone runs honor libpq defaults.
Place `<!-- source: example/tutorial/main.cpp -->` immediately above a `c++` fence for a contiguous excerpt. Use the same convention for a regression test.
Build the examples and run `ctest --preset dev -L example -V` with a [dedicated database](#full-suite). Run any integration tests referenced by excerpts too.
Review the surrounding prose, overload constraints, defaults, lifetime requirements and failure paths separately. The check does not validate remote links or compare unmarked fragments with source files.

## Formatting

Use clang-format 22.x or 23.x locally with the repository's [`.clang-format`](../.clang-format).
CI uses the latest available 23.x release. If the results differ, follow CI.

Run this check from the repository root to verify all tracked C++ files without modifying them.

```sh
git ls-files -z -- '*.hpp' '*.cpp' |
   xargs -0 clang-format --dry-run --Werror
```

## Compatibility

- Before 1.0, favor design corrections over compatibility. Keep compatibility
  aliases only for concrete migration needs.
- From 1.0, preserve source, behavioral and build compatibility within each
  stable major version. Cover public headers, APIs, customization points,
  version macros and documented build interfaces.
- Exclude `tao::pq::internal` and internal headers. Transitive includes and
  exact diagnostic wording can change unless guaranteed. Investigate gaps
  before classifying undocumented interfaces as private.
- Documented public requirements and guarantees are commitments. Stronger
  preconditions, weaker guarantees, higher minimum requirements and dropped
  support break compatibility, even through documentation alone.
- Assess source, behavioral, binary and build effects separately. Check
  overload resolution, constraints, defaults, exception specifications,
  lifetimes and silent changes to data interpretation, even in fixes.
- Avoid needless ABI changes. We do not guarantee binary compatibility
  across versions. Rebuild taoPQ and dependent code with matching headers.
- Weigh migration costs. Prefer documented replacements and deprecation
  before removal. Consider builds that treat deprecation warnings as errors.
- If correctness conflicts with a public contract, prioritize correctness.
  Discuss alternatives, compatibility, migration and versioning with the
  maintainer before changing the contract. Never redefine valid usage as
  misuse to accommodate an implementation limitation.

## Versioning

Apply [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html) to taoPQ's public API, documented behavior and build requirements.
Use the [compatibility policy](#compatibility) to classify changes.
From 1.0, use patch releases for compatible fixes, minor releases for compatible additions and deprecations, and major releases for breaking changes.
Distinguish development builds and prereleases from stable releases. Never replace a published release under the same version.

CMake generates the version macros exposed by `tao/pq/version.hpp`, the CMake package version and `taopq.pc` from the top-level CMake project version.
Use the `taocpp::taopq` target to pick up both the source and generated headers.
For 0.x releases, a versioned CMake request must match the major, minor and patch (`ExactVersion`). Avoid version ranges for 0.x because CMake checks only the lower endpoint with this policy.
From 1.0, the package accepts the requested version or a newer release within the same major version (`SameMajorVersion`).
An explicit `EXACT` request requires the specified version. An unversioned request skips the version check.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
