cmake_minimum_required(VERSION 3.25)
project(taopq_libuv_task LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUV REQUIRED IMPORTED_TARGET libuv>=1.40)

add_executable(libuv_task main.cpp)
target_link_libraries(libuv_task PRIVATE taocpp::taopq PkgConfig::LIBUV)
