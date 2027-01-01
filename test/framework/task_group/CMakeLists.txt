cmake_minimum_required(VERSION 3.25)
project(taopq_task_group_test LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0>=2.36)
pkg_check_modules(LIBEVENT REQUIRED IMPORTED_TARGET libevent_core>=2.1)
pkg_check_modules(LIBUV REQUIRED IMPORTED_TARGET libuv>=1.40)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core)

add_executable(task_group_test main.cpp)
target_include_directories(task_group_test PRIVATE ../..)
target_link_libraries(task_group_test PRIVATE taocpp::taopq
  PkgConfig::GLIB PkgConfig::LIBEVENT PkgConfig::LIBUV Qt6::Core)
