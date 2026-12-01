# Installation

## Using CMake

Building the current taoPQ source with CMake requires CMake 3.23 or newer for [header file sets➚](https://cmake.org/cmake/help/v3.23/command/target_sources.html#file-sets), a C++20 toolchain, and the libpq development headers and library. See [Requirements](Requirements.md).

To build taoPQ alongside your application, put the following in `CMakeLists.txt` next to `main.cpp`.

```cmake
cmake_minimum_required(VERSION 3.23)
project(example LANGUAGES CXX)

include(FetchContent)
FetchContent_Declare(
   taocpp-taopq
   GIT_REPOSITORY https://github.com/taocpp/taopq
   GIT_TAG main
)
FetchContent_MakeAvailable(taocpp-taopq)

add_executable(example main.cpp)
target_link_libraries(example PRIVATE taocpp::taopq)
```

Configure and build from the application directory.

```sh
cmake -S . -B build
cmake --build build
```

`FetchContent` downloads taoPQ during configuration. Pin `GIT_TAG` to a commit for reproducible builds.
The `taocpp::taopq` target propagates libpq and the C++20 requirement to the application.

---

## Using Conan

You can install a pre-built binary for taoPQ or build it from source using [Conan](https://conan.io/). Use the following command:

```bash
conan install --requires="taocpp-taopq/[*]" --build=missing
```

The taoPQ Conan recipe is maintained by the Conan community. If the version is out of date, please [create an issue or pull request](https://github.com/conan-io/conan-center-index) on the ConanCenterIndex repository.


This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
