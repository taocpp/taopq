# Installation

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

## Using CMake

Building the current taoPQ source with CMake requires CMake 3.25 or newer, a C++23 toolchain, and the headers and library for libpq 17 or newer. See [Requirements](Requirements.md).

### GCC on macOS

With Homebrew GCC 16.2 on arm64 macOS, the dynamic loader can select Apple's libc++ implementation of `std::nested_exception` while libstdc++ handles the original exception.
The nested cause can be lost and `std::rethrow_if_nested()` can terminate the process. Optimization can mask the problem.

Use Apple Clang with libc++ or enable hidden inline symbols for **both taoPQ and the application** when using GCC.
If you compare addresses of inline functions across shared libraries, review [GCC's visibility rules](https://gcc.gnu.org/onlinedocs/gcc/C_002b_002b-Dialect-Options.html#index-fvisibility-inlines-hidden) first.

With CMake, add [`-DCMAKE_VISIBILITY_INLINES_HIDDEN=ON`](https://cmake.org/cmake/help/latest/variable/CMAKE_VISIBILITY_INLINES_HIDDEN.html) when configuring each project. For example, configure a fresh release build of taoPQ as follows.

```sh
CXX=g++-16 cmake --fresh --preset release -DCMAKE_VISIBILITY_INLINES_HIDDEN=ON
```

With `FetchContent`, set the option when configuring the parent project. With other build systems, compile both with `-fvisibility-inlines-hidden`.
The installed target and pkg-config metadata do not propagate this option. Rebuild both taoPQ and the application.

### Installing from source

From the taoPQ checkout, build and install the static library and headers without tests or examples.

```sh
cmake --preset release
cmake --build --preset release
cmake --install build/release --config Release --prefix "$HOME/.local"
```

Ubuntu 24.04 ships libpq 16. Use the [PostgreSQL apt repository➚](https://www.postgresql.org/download/linux/ubuntu/) to install a newer `libpq-dev`.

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
cmake --fresh --preset release -DTAOPQ_PG_CONFIG="$(brew --prefix libpq)/bin/pg_config"
```

Use a fresh build directory or `--fresh` when switching installations because CMake caches the discovered headers and library.
Setting `PostgreSQL_ROOT` or supplying `PostgreSQL_INCLUDE_DIR` and `PostgreSQL_LIBRARY` directly takes precedence over `pg_config`.
Cross-compilation skips `pg_config` entirely. Use your toolchain's search paths or point CMake at the target installation.

### Using the installed package

In your application, link the installed target after defining your executable.

```cmake
find_package(taopq CONFIG REQUIRED)
target_link_libraries(example PRIVATE taocpp::taopq)
```

Configure the application with `cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/.local"`.
The package locates libpq automatically. See [Development](Development.md) for running the tests.

For a specific pre-1.0 release, give all three version components, for example `find_package(taopq 0.10.0 EXACT CONFIG REQUIRED)`.
The [version policy](Development.md#versioning) explains which versions CMake accepts. Pin a commit when you need a specific development revision.

### Using FetchContent

`FetchContent` downloads taoPQ during configuration. For reproducible builds, replace `<full-commit-hash>` with the full hash of a published commit that matches these instructions.
Put the following in `CMakeLists.txt` next to `main.cpp`.

```cmake
cmake_minimum_required(VERSION 3.25)
project(example LANGUAGES CXX)

include(FetchContent)
FetchContent_Declare(
   taocpp-taopq
   GIT_REPOSITORY https://github.com/taocpp/taopq
   GIT_TAG <full-commit-hash>
)
FetchContent_MakeAvailable(taocpp-taopq)

add_executable(example main.cpp)
target_link_libraries(example PRIVATE taocpp::taopq)
```

Configure and build from the application directory.

```sh
cmake -S . -B build
cmake --build build --parallel 4
```

The `taocpp::taopq` target propagates libpq and the C++23 requirement to the application.

---

## Using pkg-config

[Installing from source](#installing-from-source) also installs `taopq.pc` under `<libdir>/pkgconfig`.
Building and installing taoPQ does not require pkg-config.

For the local prefix above and the default `lib` directory, use the following commands to compile a C++23 application.

```sh
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
pkg-config --modversion taopq
c++ -std=c++23 main.cpp $(pkg-config --cflags --libs taopq) -o example
```

If you set `CMAKE_INSTALL_LIBDIR`, substitute that directory for `lib`.
pkg-config must also be able to find `libpq.pc`. For Homebrew's libpq, add its directory to the search path before running the commands above.

```sh
export PKG_CONFIG_PATH="$(brew --prefix libpq)/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
```

For static linking, use `pkg-config --static --cflags --libs taopq` to include private dependencies.
The `--static` option supplies additional linker flags. Your linker determines which archives or shared libraries to use.

---

## Using Conan

Check the [community Conan recipe](https://github.com/conan-io/conan-center-index) for the version you need. The following command accepts any available version. Pin a compatible release for reproducible builds.

```bash
conan install --requires="taocpp-taopq/[*]" --build=missing
```


This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
