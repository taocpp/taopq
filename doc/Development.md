# Development

Install the [build requirements](Requirements.md), including the development files for libpq 17 or newer.
CTest comes with CMake. The presets use CMake's default generator, typically Unix Makefiles on macOS and Linux or Visual Studio on Windows.
To opt into Ninja, set `CMAKE_GENERATOR=Ninja` before the first configure.

## Build and test

Use a dedicated PostgreSQL database for integration tests. They create and drop tables.
With a local server and a role allowed to create databases, run the following from the repository root.

```sh
createdb taopq_test
export TAOPQ_TEST_DATABASE='dbname=taopq_test'
cmake --workflow --preset dev
```

The workflow configures a Debug build in `build/dev`, builds with strict warnings treated as errors, and runs CTest.
To run the steps separately or select tests, use the following commands.

```sh
cmake --preset dev
cmake --build --preset dev --parallel
ctest --preset dev --parallel 4
ctest --preset dev -L unit
ctest --preset dev -L integration
ctest --preset dev -R '^transaction$'
ctest --preset dev --rerun-failed
```

With `BUILD_TESTING=ON` (the default), unit tests are always built.
Set `TAOPQ_BUILD_INTEGRATION_TESTS=OFF` to build only unit tests or `BUILD_TESTING=OFF` to disable all tests.
To run the unit tests without a server, use a separate build directory.

```sh
cmake -S . -B build/unit -DTAOPQ_BUILD_INTEGRATION_TESTS=OFF -DTAOPQ_BUILD_EXAMPLES=OFF
cmake --build build/unit --config Debug --parallel
ctest --test-dir build/unit -C Debug --output-on-failure --no-tests=error
```

The `ubsan` preset enables `TAOPQ_TEST_UBSAN` to verify that sanitizer errors terminate the test process.

## Checking toolchain versions

CI configures builds with `-DTAOPQ_REPORT_VERSIONS=ON`.
CMake reports its version, generator, C++ compiler and compiler path.
The build runs a small executable that prints the standard library version and the linked libpq version.
If `TAOPQ_TEST_DATABASE` is set, it also queries the server version.
To repeat the check after configuration, run `cmake --build --preset dev --target report_versions` for a development build with this option enabled.

## Test an installation

The standalone consumer project checks the installed CMake package.
Enable `TAOPQ_TEST_PKG_CONFIG` to check the pkg-config metadata as well.
After building the `release` preset, run the following commands.

```sh
cmake --install build/release --config Release --prefix "$PWD/build/stage"
cmake -S test/installation -B build/consumer -DCMAKE_PREFIX_PATH="$PWD/build/stage" -DTAOPQ_TEST_PKG_CONFIG=ON
cmake --build build/consumer --config Release
ctest --test-dir build/consumer -C Release --output-on-failure --no-tests=error
```

## Other targets and presets

* Build just the library with `cmake --build --preset dev --target taopq`.
* Run the version example with `PGDATABASE='dbname=taopq_test' cmake --build --preset dev --target examples`.
* Clean compiled files with `cmake --build --preset dev --target clean`.
* Use `ci` for Release builds with tests or [`release` for installation](Installation.md#installing-from-source).
* With a supported compiler, substitute `asan`, `ubsan`, `tsan` or `lsan` for `dev` in the separate configure, build and test commands to run with AddressSanitizer, UndefinedBehaviorSanitizer, ThreadSanitizer or LeakSanitizer respectively.

## Versioning

Update `VERSION` in the top-level `project()` call for each release.
CMake generates the version macros exposed by `tao/pq/version.hpp`, the CMake package version and `taopq.pc` from that value.
Use the `taocpp::taopq` target to pick up both the source and generated headers.

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
