# Installation

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

For a first application, [install from source](#installing-from-source) and
use the installed CMake package. The example prints `Hello, Ada` without creating tables.

| Goal | Start here |
|---|---|
| Try taoPQ from a checkout without installing it | [Tutorial](Getting-Started.md#build-and-run) |
| Install the library and headers | [Build from source](#installing-from-source) |
| Use an existing installation with CMake | [Installed package](#using-the-installed-package) |
| Build taoPQ as part of your application | [FetchContent](#using-fetchcontent) |
| Compile with another build system | [pkg-config](#using-pkg-config) |
| Find a community package | [Conan](#using-conan) |

<a name="using-cmake"></a>

## Installing from source

Check the [build requirements](Requirements.md#at-a-glance) and install the
libpq development files. Use the same toolchain for taoPQ and your application.
The CMake build commands work in a POSIX shell or PowerShell.

Before configuring either build, check the [GCC workaround](#gcc-on-macos)
if you use GCC on macOS. If you have multiple PostgreSQL installations,
[select the same libpq](#selecting-libpq) for both builds.

Ubuntu 24.04 ships libpq 16. Use the [PostgreSQL apt repository➚](https://www.postgresql.org/download/linux/ubuntu/) to install a newer `libpq-dev`.

If you already have a checkout, start in its root. Otherwise, clone the
development branch from the directory where you keep your projects.

```sh
git clone https://github.com/taocpp/taopq.git
cd taopq
```

For reproducible builds, check out a specific [release](https://github.com/taocpp/taopq/releases)
or commit and use the documentation from that revision.

From the checkout, install the static library and headers under `$HOME/.local`.
The release preset skips tests and examples.

```sh
cmake --preset release
cmake --build --preset release
cmake --install build/release --config Release --prefix "$HOME/.local"
```

## Using the installed package

Check the [CMake prerequisites](#installing-from-source) and use a separate application
directory. For example, keep your project alongside the checkout.

```text
taopq/
my-application/
    CMakeLists.txt
    main.cpp
```

In `my-application`, save the following as `CMakeLists.txt`.

```cmake
cmake_minimum_required(VERSION 3.25)
project(example LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
add_executable(example main.cpp)
target_link_libraries(example PRIVATE taocpp::taopq)
```

The `taocpp::taopq` target supplies the include paths, libpq and the C++23 requirement.
You can also [request a specific version](#requesting-a-specific-cmake-package-version).

## Run a first query

Save this program as `main.cpp` in the same directory as the
[application's `CMakeLists.txt`](#using-the-installed-package).
An empty connection string uses [libpq defaults and environment variables](Connection.md#creating-a-connection).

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

From the application directory, build the example. If you installed taoPQ
elsewhere, replace `$HOME/.local` with your installation prefix.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/.local"
cmake --build build --config Release
```

### Run the application

Replace `taopq_demo` with the name of an existing database. If you have a
local server and permission to create databases, you can create one with
`createdb taopq_demo`.

In a POSIX shell with a single-configuration generator, run

```sh
PGDATABASE=taopq_demo ./build/example
```

In PowerShell with Visual Studio, run

```powershell
$env:PGDATABASE = 'taopq_demo'
.\build\Release\example.exe
```

Multi-configuration generators normally put the executable in `build/Release`.
With single-configuration Ninja on Windows, use `.\build\example.exe`.

Expect `Hello, Ada`. If the connection fails, check the database name and
[connection settings](Connection.md#creating-a-connection).
[Check diagnostics for sensitive data](Error-Handling.md#reporting-errors)
before sharing error output.

The [tutorial](Getting-Started.md) continues with inserts, transactions and nullable results.

## Using FetchContent

To build without installing taoPQ separately, replace the `find_package` line in the [application's `CMakeLists.txt`](#using-the-installed-package) with the following block.
Replace `<full-commit-hash>` with the full hash of a [published commit](https://github.com/taocpp/taopq/commits/main/)
matching these instructions. With a matching checkout, run `git rev-parse HEAD`
in that checkout to obtain its hash.

```cmake
include(FetchContent)
FetchContent_Declare(
   taocpp-taopq
   GIT_REPOSITORY https://github.com/taocpp/taopq
   GIT_TAG <full-commit-hash>
)
FetchContent_MakeAvailable(taocpp-taopq)
```

You need Git and the [same build prerequisites](#installing-from-source) as a source
installation. CMake downloads taoPQ during configuration. From the application
directory containing [`main.cpp`](#run-a-first-query), run

```sh
cmake -S . -B build
cmake --build build --config Release
```

[Run the application](#run-the-application) to check the result.

## Using pkg-config

[Installing from source](#installing-from-source) also installs `taopq.pc` under `<libdir>/pkgconfig`.
Building and installing taoPQ does not require pkg-config.

From the application directory, check that pkg-config finds libpq 17 or newer
and the intended taoPQ installation. If either check fails,
[set the search path](#setting-the-pkg-config-search-path) and repeat it.

```sh
pkg-config --modversion libpq
pkg-config --modversion taopq
```

With GCC on macOS, add [`-fvisibility-inlines-hidden`](#gcc-on-macos) when
compiling both taoPQ and your application. pkg-config omits this flag.

In a POSIX shell with GCC or Clang, compile [`main.cpp`](#run-a-first-query)
and run it against [your database](#run-the-application).

```sh
c++ -std=c++23 main.cpp -o example \
   $(pkg-config --cflags --libs taopq)
PGDATABASE=taopq_demo ./example
```

Expect `Hello, Ada`. For static linking, use
`pkg-config --static --cflags --libs taopq` to include private dependencies.
Your linker determines which archives or shared libraries to use.
On Windows, prefer the [CMake target](#using-the-installed-package).
It links Winsock automatically. The pkg-config metadata lists `ws2_32`
as a private dependency.

### Setting the pkg-config search path

Prepend the directories containing the missing `.pc` files to `PKG_CONFIG_PATH`.
For the [local installation](#installing-from-source), use the following
in the same POSIX shell. If you set `CMAKE_INSTALL_LIBDIR`, substitute that
directory for `lib`.

```sh
pc_dir="$HOME/.local/lib/pkgconfig"
export PKG_CONFIG_PATH="$pc_dir${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
```

If `libpq.pc` is missing from the search path or the version is too old,
set `pc_dir` to the directory containing the desired `libpq.pc` and repeat
the `export` command. Common locations include

- `$(pg_config --libdir)/pkgconfig` for the PostgreSQL installation on your path
- `$(brew --prefix libpq)/lib/pkgconfig` for Homebrew's standalone libpq

## Using Conan

The [community recipe on ConanCenter](https://conan.io/center/recipes/taocpp-taopq)
may package a different revision from this development manual. Check the
available versions and follow the recipe's integration instructions.
Pin a compatible version for reproducible builds. The following command
accepts any available version.

```bash
conan install --requires="taocpp-taopq/[*]" --build=missing
```

## Configuration and troubleshooting

The examples in this section use a POSIX shell.

### Selecting libpq

For native builds, taoPQ looks for `pg_config` and uses its `--includedir` and `--libdir` output as CMake search hints.
This works with versioned Homebrew installations even when CMake does not know the PostgreSQL release.
If the tool is missing or cannot report both directories, CMake uses its normal PostgreSQL search.
CMake checks the [minimum libpq version](Requirements.md#at-a-glance) in either case.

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

### Explicit text lengths

**Enable this only with a tested runtime libpq.** The option relies on undocumented behavior.
The CMake option `TAOPQ_USE_EXPLICIT_TEXT_LENGTHS` defaults to `OFF`.
To enable [explicit lengths for direct text parameters](Parameter-Type-Conversion.md#explicit-text-lengths), configure taoPQ with `cmake --preset release -DTAOPQ_USE_EXPLICIT_TEXT_LENGTHS=ON` before building and installing.
With FetchContent, set the option before `FetchContent_MakeAvailable()`.
The generated headers record the setting. Rebuild consumers when changing it.

Run the [text input integration test](../maintenance/Testing.md#testing-explicit-text-lengths) with the option enabled before deployment and after each libpq update.

### Requesting a specific CMake package version

For a specific pre-1.0 release, give all three version components, for example `find_package(taopq 0.10.0 EXACT CONFIG REQUIRED)`.
The [version policy](Development.md#versioning) explains which versions CMake accepts. Pin a commit when you need a specific development revision.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
