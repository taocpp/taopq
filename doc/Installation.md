# Installation

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use the installed library with [CMake](#using-the-installed-package) or [pkg-config](#using-pkg-config).
To build taoPQ as part of your CMake project, use [FetchContent](#using-fetchcontent).

[Install from source](#installing-from-source) · [Run a first query](#run-a-first-query) · [Select libpq](#selecting-libpq) · [Use Conan](#using-conan)

## Using CMake

You need CMake 3.25 or newer, a [C++23 toolchain](Requirements.md) and the headers and library for libpq 17 or newer.
If you use GCC on macOS, [configure both builds for nested exceptions](#gcc-on-macos).
If you have multiple PostgreSQL installations, [select the matching libpq](#selecting-libpq) for both builds.

Ubuntu 24.04 ships libpq 16. Use the [PostgreSQL apt repository➚](https://www.postgresql.org/download/linux/ubuntu/) to install a newer `libpq-dev`.

### Installing from source

From the taoPQ checkout, build and install the static library and headers without tests or examples.

```sh
cmake --preset release
cmake --build --preset release
cmake --install build/release --config Release \
   --prefix "$HOME/.local"
```

### Explicit text lengths

The CMake option `TAOPQ_USE_EXPLICIT_TEXT_LENGTHS` defaults to `OFF`.
To enable [explicit lengths for direct text parameters](Parameter-Type-Conversion.md#explicit-text-lengths), configure taoPQ with `cmake --preset release -DTAOPQ_USE_EXPLICIT_TEXT_LENGTHS=ON` before building and installing.
With FetchContent, set the option before `FetchContent_MakeAvailable()`.
The generated headers record the setting. Rebuild consumers when changing it.

**Enable this only with a tested runtime libpq.** The option relies on undocumented behavior.
Run the [text input integration test](../maintenance/Testing.md#testing-explicit-text-lengths) with the option enabled before deployment and after each libpq update.

### Using the installed package

In your application directory, put the following in `CMakeLists.txt` alongside [`main.cpp`](#run-a-first-query).

```cmake
cmake_minimum_required(VERSION 3.25)
project(example LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
add_executable(example main.cpp)
target_link_libraries(example PRIVATE taocpp::taopq)
```

The `taocpp::taopq` target supplies the include paths, libpq and the C++23 requirement.

For a specific pre-1.0 release, give all three version components, for example `find_package(taopq 0.10.0 EXACT CONFIG REQUIRED)`.
The [version policy](Development.md#versioning) explains which versions CMake accepts. Pin a commit when you need a specific development revision.

### Run a first query

Save this program as `main.cpp` next to the [application's `CMakeLists.txt`](#using-the-installed-package). It needs a [UTF-8 database](Requirements.md#text-encoding) and creates no tables.
An empty connection string uses [libpq defaults and environment variables](Connection.md#creating-a-connection).
[Check diagnostics for sensitive data](Error-Handling.md#reporting-errors) before sharing error output.

```c++
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

#include <tao/pq.hpp>

auto main() -> int
{
   try {
      const auto connection = tao::pq::connection::create( "" );

      const auto result = connection->execute(
         "SELECT 'Hello, ' || $1", "Ada" );
      std::cout << result.as< std::string >() << '\n';
      return EXIT_SUCCESS;
   }
   catch( const std::exception& e ) {
      std::cerr << e.what() << '\n';
      return EXIT_FAILURE;
   }
}
```

Build from the application directory. Set `CMAKE_PREFIX_PATH` to your [installation prefix](#installing-from-source).
The last command assumes a local database named `taopq_demo`. Substitute your own database name.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build --config Release
PGDATABASE=taopq_demo ./build/example
```

With a multi-configuration generator, look under `build/Release`. With [pkg-config](#using-pkg-config), run `PGDATABASE=taopq_demo ./example`.
The program prints `Hello, Ada`. The [tutorial](Getting-Started.md) continues with inserts, transactions and nullable results.

### Using FetchContent

To build without installing taoPQ separately, replace the `find_package` line in the [application's `CMakeLists.txt`](#using-the-installed-package) with the following block.
Replace `<full-commit-hash>` with the full hash of a published commit that matches these instructions.

```cmake
include(FetchContent)
FetchContent_Declare(
   taocpp-taopq
   GIT_REPOSITORY https://github.com/taocpp/taopq
   GIT_TAG <full-commit-hash>
)
FetchContent_MakeAvailable(taocpp-taopq)
```

CMake downloads taoPQ during configuration. Run these commands from the application directory.

```sh
cmake -S . -B build
cmake --build build --config Release
```

### Selecting libpq

For native builds, taoPQ looks for `pg_config` and uses its `--includedir` and `--libdir` output as CMake search hints.
This works with versioned Homebrew installations even when CMake does not know the PostgreSQL release.
If the tool is missing or cannot report both directories, CMake uses its normal PostgreSQL search.
In all cases, CMake checks for libpq 17 or newer.

To select a specific installation, pass `-DTAOPQ_PG_CONFIG=/path/to/pg_config` when configuring taoPQ or an application that uses the installed package.
This restricts the client search to the reported directories even when `CMAKE_PREFIX_PATH` contains another installation.
With this option, taoPQ skips automatic server header discovery. It preserves an explicitly supplied `PostgreSQL_TYPE_INCLUDE_DIR`.
Configuration fails if the selected tool cannot report valid directories or the required headers or library are missing.
For example, to use Homebrew's standalone libpq, run

```sh
cmake --fresh --preset release \
   -DTAOPQ_PG_CONFIG="$(brew --prefix libpq)/bin/pg_config"
```

Use a fresh build directory or `--fresh` when switching installations because CMake caches the discovered headers and library.
Setting `PostgreSQL_ROOT` or supplying `PostgreSQL_INCLUDE_DIR` and `PostgreSQL_LIBRARY` directly takes precedence over `pg_config`.
Cross-compilation skips `pg_config` entirely. Use your toolchain's search paths or point CMake at the target installation.

### GCC on macOS

With Homebrew GCC 16.2 on arm64 macOS, the dynamic loader can select Apple's libc++ implementation of `std::nested_exception` while libstdc++ handles the original exception.
The nested cause can be lost and `std::rethrow_if_nested()` can terminate the process. Optimization can mask the problem.

Use Apple Clang with libc++ or enable hidden inline symbols for **both taoPQ and the application** when using GCC.
If you compare addresses of inline functions across shared libraries, review [GCC's visibility rules](https://gcc.gnu.org/onlinedocs/gcc/C_002b_002b-Dialect-Options.html#index-fvisibility-inlines-hidden) first.

With CMake, add [`-DCMAKE_VISIBILITY_INLINES_HIDDEN=ON`](https://cmake.org/cmake/help/latest/variable/CMAKE_VISIBILITY_INLINES_HIDDEN.html) when configuring each project. For example, configure a fresh release build of taoPQ as follows.

```sh
CXX=g++-16 cmake --fresh --preset release \
   -DCMAKE_VISIBILITY_INLINES_HIDDEN=ON
```

With `FetchContent`, set the option when configuring the parent project. With other build systems, compile both with `-fvisibility-inlines-hidden`.
The installed target and pkg-config metadata do not propagate this option. Rebuild both taoPQ and the application.

## Using pkg-config

[Installing from source](#installing-from-source) also installs `taopq.pc` under `<libdir>/pkgconfig`.
Building and installing taoPQ does not require pkg-config.

Run `pkg-config --modversion libpq`. If it fails or reports a version below 17, add the directory containing the desired `libpq.pc` to `PKG_CONFIG_PATH`.
For example, if that file is under `$(pg_config --libdir)/pkgconfig`, run

```sh
pc_dir="$(pg_config --libdir)/pkgconfig"
old_path=${PKG_CONFIG_PATH:-}
export PKG_CONFIG_PATH="$pc_dir${old_path:+:$old_path}"
```

For Homebrew's standalone libpq, use the following commands if `pg_config` is missing or points to a different installation.

```sh
pc_dir="$(brew --prefix libpq)/lib/pkgconfig"
old_path=${PKG_CONFIG_PATH:-}
export PKG_CONFIG_PATH="$pc_dir${old_path:+:$old_path}"
```

For the local prefix above, compile [`main.cpp`](#run-a-first-query) as follows. If you set `CMAKE_INSTALL_LIBDIR`, substitute that directory for `lib`.

```sh
pc_dir="$HOME/.local/lib/pkgconfig"
old_path=${PKG_CONFIG_PATH:-}
export PKG_CONFIG_PATH="$pc_dir${old_path:+:$old_path}"
pkg-config --modversion taopq
c++ -std=c++23 main.cpp -o example \
   $(pkg-config --cflags --libs taopq)
```

For static linking, use `pkg-config --static --cflags --libs taopq` to include private dependencies.
The `--static` option supplies additional linker flags. Your linker determines which archives or shared libraries to use.

## Using Conan

Check the [community Conan recipe](https://github.com/conan-io/conan-center-index) for the version you need. The following command accepts any available version. Pin a compatible release for reproducible builds.

```bash
conan install --requires="taocpp-taopq/[*]" --build=missing
```

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
