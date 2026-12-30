cmake_minimum_required(VERSION 3.25)
project(taopq_libuv_wait LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUV REQUIRED IMPORTED_TARGET libuv>=1.40)

add_executable(libuv_wait wait.cpp)
target_include_directories(libuv_wait PRIVATE ../../../integration/libuv ../..)
target_link_libraries(libuv_wait PRIVATE taocpp::taopq PkgConfig::LIBUV)
